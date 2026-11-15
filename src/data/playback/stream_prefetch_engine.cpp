// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "data/playback/stream_prefetch_engine.h"
#include "data/stream_audio_data.h"
#include "core/audio_config.h"
#include "LL_MOE_LOG.h"
#include <chrono>
#include <cstring>

StreamPrefetchEngine::StreamPrefetchEngine(std::unique_ptr<StreamAudioData> cursor,
                                           int loop_count)
    : cursor_(std::move(cursor)), loop_count_(loop_count) {
    if (!cursor_ || !cursor_->is_valid()) {
        LL_MOE_CORE_ERROR("StreamPrefetchEngine: 无效游标");
        finished_.store(true);
        return;
    }

    spec_ = cursor_->get_audio_spec();
    total_frames_ = cursor_->get_total_frames();
    channels_ = spec_.channels;
    bytes_per_frame_ = sizeof(float) * channels_;

    // 不变量：流式游标已重采样到设备率、decoder 输出 F32、total 已知
    if (spec_.format != SDL_AUDIO_F32 || total_frames_ == 0 ||
        channels_ <= 0 || spec_.freq <= 0) {
        LL_MOE_CORE_ERROR("StreamPrefetchEngine: 不支持的数据格式 fmt={} total={} ch={} rate={}",
                          static_cast<int>(spec_.format), total_frames_, channels_, spec_.freq);
        finished_.store(true);
        return;
    }

    chunk_frames_ = MoeAudioCfg::PREFETCH_CHUNK_MS * spec_.freq / 1000;
    ring_frames_  = MoeAudioCfg::PREFETCH_RING_MS  * spec_.freq / 1000;
    // 下限：环形缓冲区至少容纳 2 个 chunk（写一块、读一块），否则填充线程与音频线程会互相等待
    if (ring_frames_ < chunk_frames_ * 2) ring_frames_ = chunk_frames_ * 2;
    if (chunk_frames_ < 1) chunk_frames_ = 1;
    if (ring_frames_  < 1) ring_frames_ = 1;

    ma_result r = ma_pcm_rb_init(ma_format_f32, static_cast<ma_uint32>(channels_),
                                 static_cast<ma_uint32>(ring_frames_),
                                 nullptr, nullptr, &ring_);
    if (r != MA_SUCCESS) {
        LL_MOE_CORE_ERROR("StreamPrefetchEngine: ring 初始化失败 {}", static_cast<int>(r));
        finished_.store(true);
        return;
    }
    ring_initialized_ = true;

    fill_thread_ = std::thread(&StreamPrefetchEngine::fill_loop, this);
    LL_MOE_CORE_DEBUG("StreamPrefetchEngine: 启动 {}Hz {}ch ring={}帧 chunk={}帧",
                      spec_.freq, channels_, ring_frames_, chunk_frames_);
}

StreamPrefetchEngine::~StreamPrefetchEngine() {
    stop();
    if (ring_initialized_) {
        ma_pcm_rb_uninit(&ring_);
    }
}

void StreamPrefetchEngine::fill_loop() {
    uint64_t processed_gen = 0;
    int current_loop = 0;

    while (!stop_requested_.load(std::memory_order_acquire)) {
        // 1. seek 后的重新预取：重定位游标并清空环形缓冲区（丢弃旧数据）
        uint64_t gen = seek_generation_.load(std::memory_order_acquire);
        if (gen > processed_gen) {
            uint64_t target = seek_target_.load(std::memory_order_relaxed);
            cursor_->seek(target);
            ma_pcm_rb_reset(&ring_);
            processed_gen = gen;
            finished_.store(false, std::memory_order_release);  // 先清 finished（seek 复活）
            seek_processed_.store(gen, std::memory_order_release);  // 再回执
        }

        // 2. 直接解码写入环形缓冲区（acquire_write 返回连续可写帧，0 表示缓冲区已满，轮询等待）
        uint32_t want = static_cast<uint32_t>(chunk_frames_);
        void* dst = nullptr;
        ma_pcm_rb_acquire_write(&ring_, &want, &dst);
        if (want == 0) {
            std::this_thread::sleep_for(
                std::chrono::milliseconds(MoeAudioCfg::PREFETCH_POLL_MS));
            continue;
        }

        uint64_t n = cursor_->read_next(dst, want);
        if (n > 0) {
            ma_pcm_rb_commit_write(&ring_, static_cast<ma_uint32>(n));
        }
        else {
            // 一轮末尾：跨轮部分读已由 read_next 返回短 n 天然处理，此处 n==0 即 EOF
            int lc = loop_count_.load(std::memory_order_relaxed);
            if (lc == -1 || current_loop < lc - 1) {
                ++current_loop;
                cursor_->seek(0);
            }
            else {
                // 单轮播完：填充线程停在等待状态（不退出），等待 seek 唤醒或 stop；
                // 音频线程取完缓冲区数据后判断 finished() → Completed。
                // 保持线程存活，保证播完后仍可通过 seek 继续预取。
                finished_.store(true, std::memory_order_release);
                while (!stop_requested_.load(std::memory_order_acquire)) {
                    if (seek_generation_.load(std::memory_order_acquire) > processed_gen) break;
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(MoeAudioCfg::PREFETCH_POLL_MS));
                }
            }
        }
    }
}

uint64_t StreamPrefetchEngine::drain(void* buffer, uint64_t frame_count) {
    uint64_t got = 0;
    uint8_t* dst = static_cast<uint8_t*>(buffer);

    while (got < frame_count) {
        uint32_t want = static_cast<uint32_t>(frame_count - got);
        void* src = nullptr;
        ma_pcm_rb_acquire_read(&ring_, &want, &src);  // want = 连续可读帧（上限为回绕边界）
        if (want == 0) break;                         // 缓冲区空（欠载或已播完）
        std::memcpy(dst + got * bytes_per_frame_, src,
                    static_cast<size_t>(want) * bytes_per_frame_);
        ma_pcm_rb_commit_read(&ring_, want);
        got += want;
    }

    if (got > 0) {
        advance_play_frame(got);
    }
    if (got < frame_count && !finished_.load(std::memory_order_relaxed)) {
        // underrun：填充跟不上；静音由调用方零填充补齐，这里仅计数观测
        underrun_count_.fetch_add(1, std::memory_order_relaxed);
    }
    return got;
}

void StreamPrefetchEngine::advance_play_frame(uint64_t n) {
    int lc = loop_count_.load(std::memory_order_relaxed);
    uint64_t total = total_frames_;
    uint64_t p = play_frame_.load(std::memory_order_relaxed) + n;
    if (total > 0 && (lc == -1 || lc > 1)) {
        p %= total;          // 循环态：轮内回绕
    }
    else if (p > total) {
        p = total;           // 单轮态：clamp 到 total
    }
    play_frame_.store(p, std::memory_order_relaxed);
}

bool StreamPrefetchEngine::seek(uint64_t frame) {
    play_frame_.store(frame, std::memory_order_relaxed);  // 位置同步更新（音频线程已静止）
    // 注：finished_ 由填充线程在处理 seek 时复位（单一写者）；此处不写，避免与等待状态竞争

    seek_target_.store(frame, std::memory_order_relaxed);                        // 1. 先写目标位置
    uint64_t gen = seek_generation_.fetch_add(1, std::memory_order_acq_rel) + 1; // 2. 再发布 seek 请求序号

    auto start = std::chrono::steady_clock::now();
    bool warned = false;
    while (seek_processed_.load(std::memory_order_acquire) < gen) {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        if (elapsed >= MoeAudioCfg::PREFETCH_SEEK_TIMEOUT_MS) {
            LL_MOE_CORE_ERROR("StreamPrefetchEngine::seek: 超时 {}ms（不回滚，最终可能生效，以 get_position 为准）",
                              static_cast<int>(elapsed));
            return false;
        }
        if (!warned && elapsed >= MoeAudioCfg::PREFETCH_SEEK_WARN_MS) {
            LL_MOE_CORE_WARN("StreamPrefetchEngine::seek: 慢 {}ms", static_cast<int>(elapsed));
            warned = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

void StreamPrefetchEngine::stop() {
    stop_requested_.store(true, std::memory_order_release);
    if (fill_thread_.joinable()) {
        fill_thread_.join();
    }
}

uint64_t StreamPrefetchEngine::pending_generation() const {
    uint64_t g = seek_generation_.load(std::memory_order_acquire);
    uint64_t p = seek_processed_.load(std::memory_order_acquire);
    return (g > p) ? g : 0;
}

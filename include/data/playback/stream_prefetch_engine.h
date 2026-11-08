/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include <SDL3/SDL_audio.h>
#include "miniaudio.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>

class StreamAudioData;

// ========================================================================
// StreamPrefetchEngine — 流式预取引擎（纯流水线组件，不继承 AudioBase）
//
// 把一个已 open 的流式游标（StreamAudioData，阻塞 read_next）接到一个
// SPSC 无锁环形缓冲（ma_pcm_rb，F32 交织 / 源声道 / 设备率）上：
//   - 填充线程（非 RT）持有游标，大块 read_next 解码 + 解密，直接写入 ring；
//   - 音频线程经 drain() 非阻塞取出，绝不触碰 I/O / 解码 / 解密。
//
// 线程契约：
//   - drain/finished/position 仅音频线程调用；
//   - seek/stop/set_loop_count/pending_generation 仅命令线程调用；
//   - play_frame_ 两个写者（音频线程 drain 推进、命令线程 seek 同步置），
//     由上层"静默协议"串行（seek 时音频线程已静止），填充线程永不写位置。
//
// 位置语义：position() = 当前轮内播放帧（0..total），循环态经 % total 回绕，
// 单轮态线性推进到 total 即 finished。
// ========================================================================
class StreamPrefetchEngine {
public:
    /**
     * @brief 构造引擎并启动填充线程
     * @param cursor 已 open 的流式游标（设备率、F32、total>0），引擎接管所有权
     * @param loop_count 循环次数（-1=无限，1=单轮，N=固定 N 轮）
     */
    StreamPrefetchEngine(std::unique_ptr<StreamAudioData> cursor, int loop_count);

    /**
     * @brief 停止填充线程并释放资源（join 阻塞至多一个 read_next 时长）
     */
    ~StreamPrefetchEngine();

    StreamPrefetchEngine(const StreamPrefetchEngine&) = delete;
    StreamPrefetchEngine& operator=(const StreamPrefetchEngine&) = delete;

    /**
     * @brief 非阻塞取 ≤frame_count 帧（F32 交织），0 = 当前无数据（underrun 或 finished）
     *        【音频线程调用】
     */
    uint64_t drain(void* buffer, uint64_t frame_count);

    /**
     * @brief 所有循环播完（最终 EOF）
     *        【音频线程调用】
     */
    bool finished() const { return finished_.load(std::memory_order_acquire); }

    /**
     * @brief 当前轮内播放位置（帧，0..total）
     *        【音频线程调用】
     */
    uint64_t position() const { return play_frame_.load(std::memory_order_relaxed); }

    /**
     * @brief 跳转播放位置（同步置位置 + 信号填充线程重定位 + 等回执）
     * @return true=落地(≤PREFETCH_SEEK_TIMEOUT_MS)，false=超时（不回滚，代际仍挂）
     *        【命令线程调用，静默协议下】
     */
    bool seek(uint64_t frame);

    /**
     * @brief 停止填充线程并 join
     *        【命令线程调用】
     */
    void stop();

    /**
     * @brief 输出规格缓存（构造期从游标读一次）
     */
    SDL_AudioSpec spec() const { return spec_; }

    /**
     * @brief 总帧数缓存（构造期从游标读一次）
     */
    uint64_t total_frames() const { return total_frames_; }

    /**
     * @brief 更新循环次数（填充线程 wrap 判据读取）
     *        【命令线程调用】
     */
    void set_loop_count(int n) { loop_count_.store(n, std::memory_order_relaxed); }

    /**
     * @brief 未处理的异步 seek 代际，0=无
     *        【命令线程调用；tick 用它判"挂起的 seek 是否已落地"】
     */
    uint64_t pending_generation() const;

    /**
     * @brief 欠载计数（诊断观测）
     */
    uint64_t underrun_count() const { return underrun_count_.load(std::memory_order_relaxed); }

private:
    void fill_loop();                              // 填充线程主循环
    void advance_play_frame(uint64_t n);           // drain 推进位置（% total 回绕）

    // ── 构造期缓存（只读，无原子）──
    SDL_AudioSpec spec_{};
    uint64_t total_frames_ = 0;
    int channels_ = 0;
    int bytes_per_frame_ = 0;
    int ring_frames_ = 0;
    int chunk_frames_ = 0;

    // ── 数据源与环形缓冲 ──
    std::unique_ptr<StreamAudioData> cursor_;      // 填充线程独占
    ma_pcm_rb ring_{};                             // F32 交织，SPSC 无锁
    bool ring_initialized_ = false;                // 构造失败早退时避免 uninit 未初始化对象

    // ── 控制原子（命令线程写 → 填充线程读）──
    std::atomic<bool>     stop_requested_{ false };
    std::atomic<uint64_t> seek_target_{ 0 };
    std::atomic<uint64_t> seek_generation_{ 0 };   // 发布（release）
    std::atomic<uint64_t> seek_processed_{ 0 };    // 回执（release）
    std::atomic<int>      loop_count_{ 1 };

    // ── 状态原子（填充线程写 → 音频线程读）──
    std::atomic<bool>     finished_{ false };
    std::atomic<uint64_t> underrun_count_{ 0 };

    // ── 播放位置（音频线程 drain 写 + 命令线程 seek 写，静默协议串行）──
    std::atomic<uint64_t> play_frame_{ 0 };

    std::thread fill_thread_;
};

/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "data/playback_source.h"
#include "data/sources/pcm_audio_data.h"
#include <atomic>
#include <memory>

// ========================================================================
// PcmPlaybackSource — 内存 PCM 的播放源（直读，非阻塞）
//
// PCM 是共享资产（无内部位置、可随机访问），本类用「shared_ptr<PCMAudioData>
// + 帧索引 + 循环计数」把"位置/循环/结束"收进 IPlaybackSource 语义：
// read_available 从 frame_ 读并推进、跨 loop 回绕；finished 在循环耗尽后置位。
// 每个通道持有自己的 PcmPlaybackSource（帧索引独立），共享同一个 PCMAudioData。
//
// 线程归属：read_available/finished/position 由【音频线程】调用；
// seek/set_loop_count 由【命令线程】调用。调用方先置通道 Paused 并解绑音频流，
// 确保音频线程不再访问本对象后才执行操作，因此 frame_/finished_ 不存在并发写。
// ========================================================================
class PcmPlaybackSource : public IPlaybackSource {
public:
    /**
     * @brief 构造内存 PCM 播放源
     * @param pcm 共享 PCM 数据对象
     * @param loop_count 循环次数：-1 无限循环，N 播放 N 轮
     */
    explicit PcmPlaybackSource(std::shared_ptr<PCMAudioData> pcm, int loop_count = 1)
        : pcm_(std::move(pcm)), loop_count_(loop_count) {}

    /** @brief 从当前帧索引读取数据，跨轮次时回绕；不阻塞。【音频线程】调用 */
    uint64_t read_available(void* buffer, uint64_t n) override {
        if (finished_.load(std::memory_order_relaxed)) return 0;
        uint64_t total = pcm_->get_total_frames();
        if (total == 0) {
            finished_.store(true, std::memory_order_release);
            return 0;
        }

        uint64_t got = 0;
        uint8_t* dst = static_cast<uint8_t*>(buffer);
        int bpf = get_bytes_per_frame();
        while (got < n) {
            if (frame_ >= total) {  // 一轮末尾：回绕或结束
                int lc = loop_count_.load(std::memory_order_relaxed);
                if (lc == -1 || current_loop_ < lc - 1) {
                    ++current_loop_;
                    frame_ = 0;
                }
                else {
                    finished_.store(true, std::memory_order_release);
                    break;
                }
            }
            uint64_t want = n - got;
            uint64_t r = pcm_->read_frames(dst + got * bpf, want, frame_);
            if (r == 0) break;  // 防御（frame_==total 时 read_frames 返回 0）
            frame_ += r;
            got += r;
        }
        return got;
    }

    /** @brief 所有循环是否已播完。【音频线程】调用 */
    bool finished() const override {
        return finished_.load(std::memory_order_acquire);
    }

    /** @brief 跳转到指定帧并复位结束标记（目标越界时截断到总帧数）。【命令线程】调用 */
    bool seek(uint64_t frame) override {
        uint64_t total = pcm_->get_total_frames();
        frame_ = (frame > total) ? total : frame;
        // seek 在 Completed 之前的小窗口内到达时恢复源（仅在 Playing/Paused 时允许 seek，
        // 此处复位是防御）
        finished_.store(false, std::memory_order_release);
        return true;
    }

    /** @brief 当前轮次内的播放帧位置。【音频线程】调用 */
    uint64_t position() const override { return frame_; }

    /** @brief 更新循环次数。【命令线程】调用 */
    void set_loop_count(int n) override { loop_count_.store(n, std::memory_order_relaxed); }

    /** @brief 获取底层共享 PCM 资产（供引擎判断缓存是否仍被活跃通道引用） */
    std::shared_ptr<PCMAudioData> get_pcm() const { return pcm_; }

    /** @brief 返回共享 PCM 资产的音频格式 */
    SDL_AudioSpec get_audio_spec() const override { return pcm_->get_audio_spec(); }
    /** @brief 返回共享 PCM 资产的总帧数 */
    uint64_t get_total_frames() const override { return pcm_->get_total_frames(); }
    /** @brief 按指定起始帧读取共享 PCM 数据（该接口不改变本播放源的位置） */
    uint64_t read_frames(void* buffer, uint64_t frame_count,
                         uint64_t start_frame = 0) override {
        return pcm_->read_frames(buffer, frame_count, start_frame);
    }
    /** @brief 共享 PCM 资产是否有效 */
    bool is_valid() const override { return pcm_->is_valid(); }
    /** @brief 返回共享 PCM 资产的总时长（毫秒） */
    int get_duration_ms() const override { return pcm_->get_duration_ms(); }
    /** @brief 释放对共享 PCM 资产的引用 */
    void free() override { pcm_.reset(); }

private:
    std::shared_ptr<PCMAudioData> pcm_;   ///< 共享 PCM 资产
    uint64_t frame_ = 0;                  ///< 本播放源的帧索引（每个通道独立；仅在音频线程静止时由命令线程改写）
    std::atomic<int> loop_count_{ 1 };   ///< 循环次数（-1 无限；音频线程读、命令线程写）
    int current_loop_ = 0;                ///< 已完成的轮数（音频线程私有）
    std::atomic<bool> finished_{ false };///< 循环是否耗尽（seek 可复位）
};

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
// 线程契约：read_available/finished/position 音频线程；seek/set_loop_count 命令
// 线程（静默协议下，音频线程已静止，frame_/finished_ 跨线程写无并发）。
// ========================================================================
class PcmPlaybackSource : public IPlaybackSource {
public:
    explicit PcmPlaybackSource(std::shared_ptr<PCMAudioData> pcm, int loop_count = 1)
        : pcm_(std::move(pcm)), loop_count_(loop_count) {}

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

    bool finished() const override {
        return finished_.load(std::memory_order_acquire);
    }

    bool seek(uint64_t frame) override {
        uint64_t total = pcm_->get_total_frames();
        frame_ = (frame > total) ? total : frame;
        // seek 在 Completed 前小窗内到达时复活源（Playing/Paused 门禁下 finished 恒 false，
        // 此处复位是防御）
        finished_.store(false, std::memory_order_release);
        return true;
    }

    uint64_t position() const override { return frame_; }

    void set_loop_count(int n) override { loop_count_.store(n, std::memory_order_relaxed); }

    /** 底层共享 PCM 资产（供引擎缓存"是否仍被活跃通道引用"判定用） */
    std::shared_ptr<PCMAudioData> get_pcm() const { return pcm_; }

    SDL_AudioSpec get_audio_spec() const override { return pcm_->get_audio_spec(); }
    uint64_t get_total_frames() const override { return pcm_->get_total_frames(); }
    uint64_t read_frames(void* buffer, uint64_t frame_count,
                         uint64_t start_frame = 0) override {
        return pcm_->read_frames(buffer, frame_count, start_frame);
    }
    bool is_valid() const override { return pcm_->is_valid(); }
    int get_duration_ms() const override { return pcm_->get_duration_ms(); }
    void free() override { pcm_.reset(); }

private:
    std::shared_ptr<PCMAudioData> pcm_;  // 共享 PCM 资产
    uint64_t frame_ = 0;                 // 本源的帧索引（per-channel 位置，静默协议串行）
    std::atomic<int> loop_count_{ 1 };   // 循环次数（-1 无限；音频线程读、命令线程写）
    int current_loop_ = 0;               // 已完成轮数（音频线程私有）
    std::atomic<bool> finished_{ false }; // 循环耗尽（seek 可复位）
};

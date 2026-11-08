/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "data/playback_source.h"
#include <SDL3/SDL_audio.h>
#include <memory>

class StreamPrefetchEngine;
class StreamAudioData;

// ========================================================================
// StreamPlaybackSource — 流式播放源（包装层）
//
// 实现 IPlaybackSource，内部持 StreamPrefetchEngine（填充线程 + ring），
// 负责 AudioBase 接口 + 转发到引擎：read_available→engine.drain、
// finished/position/seek/pending_generation/set_loop_count→引擎；
// spec/total 在构造期从引擎缓存（音频线程不触碰游标）。
// ========================================================================
class StreamPlaybackSource : public IPlaybackSource {
public:
    /**
     * @brief 构造播放源：cursor 交给引擎（引擎接管并起填充线程）
     * @param cursor 已 open 的流式游标（设备率、F32、total>0）
     * @param loop_count 循环次数
     */
    StreamPlaybackSource(std::unique_ptr<StreamAudioData> cursor, int loop_count);

    ~StreamPlaybackSource() override;

    StreamPlaybackSource(const StreamPlaybackSource&) = delete;
    StreamPlaybackSource& operator=(const StreamPlaybackSource&) = delete;

    uint64_t read_available(void* buffer, uint64_t n) override;
    bool finished() const override;
    bool seek(uint64_t frame) override;
    uint64_t position() const override;
    uint64_t pending_generation() const override;
    void set_loop_count(int n) override;

    SDL_AudioSpec get_audio_spec() const override { return spec_; }
    uint64_t get_total_frames() const override { return total_frames_; }
    uint64_t read_frames(void* buffer, uint64_t frame_count,
                         uint64_t start_frame = 0) override;
    bool is_valid() const override { return total_frames_ > 0; }
    int get_duration_ms() const override { return frames_to_ms(total_frames_); }
    void free() override;

private:
    std::unique_ptr<StreamPrefetchEngine> engine_;
    SDL_AudioSpec spec_{};
    uint64_t total_frames_ = 0;
};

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
// 实现 IPlaybackSource，内部持有 StreamPrefetchEngine（填充线程 + 环形缓冲），
// 负责 AudioBase 接口并转发到引擎：read_available→engine.drain、
// finished/position/seek/pending_generation/set_loop_count→引擎；
// 格式与总帧数在构造期从引擎缓存，音频线程不触碰游标。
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

    /** @brief 非阻塞取帧，内部转发到预取引擎的 drain。【音频线程】调用 */
    uint64_t read_available(void* buffer, uint64_t n) override;
    /** @brief 所有循环是否已播完。【音频线程】调用 */
    bool finished() const override;
    /** @brief 跳转播放位置，内部转发到预取引擎。【命令线程】调用 */
    bool seek(uint64_t frame) override;
    /** @brief 当前轮次内的播放帧位置。【音频线程】调用 */
    uint64_t position() const override;
    /** @brief 未完成的异步 seek 请求序号，0 表示无挂起请求 */
    uint64_t pending_generation() const override;
    /** @brief 更新循环次数。【命令线程】调用 */
    void set_loop_count(int n) override;

    /** @brief 返回构造期缓存的输出格式 */
    SDL_AudioSpec get_audio_spec() const override { return spec_; }
    /** @brief 返回构造期缓存的总帧数 */
    uint64_t get_total_frames() const override { return total_frames_; }
    /** @brief 按指定起始帧读取（流式源忽略 start_frame，按当前位置顺序读） */
    uint64_t read_frames(void* buffer, uint64_t frame_count,
                         uint64_t start_frame = 0) override;
    /** @brief 总帧数大于 0 时视为有效 */
    bool is_valid() const override { return total_frames_ > 0; }
    /** @brief 返回总时长（毫秒） */
    int get_duration_ms() const override { return frames_to_ms(total_frames_); }
    /** @brief 释放预取引擎与游标 */
    void free() override;

private:
    std::unique_ptr<StreamPrefetchEngine> engine_;
    SDL_AudioSpec spec_{};
    uint64_t total_frames_ = 0;
};

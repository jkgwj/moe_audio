// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "data/playback/stream_playback_source.h"
#include "data/playback/stream_prefetch_engine.h"
#include "data/stream_audio_data.h"

StreamPlaybackSource::StreamPlaybackSource(std::unique_ptr<StreamAudioData> cursor,
                                           int loop_count)
    : engine_(std::make_unique<StreamPrefetchEngine>(std::move(cursor), loop_count)) {
    spec_ = engine_->spec();
    total_frames_ = engine_->total_frames();
}

StreamPlaybackSource::~StreamPlaybackSource() = default;

uint64_t StreamPlaybackSource::read_available(void* buffer, uint64_t n) {
    return engine_->drain(buffer, n);
}

bool StreamPlaybackSource::finished() const {
    return engine_->finished();
}

bool StreamPlaybackSource::seek(uint64_t frame) {
    return engine_->seek(frame);
}

uint64_t StreamPlaybackSource::position() const {
    return engine_->position();
}

uint64_t StreamPlaybackSource::pending_generation() const {
    return engine_->pending_generation();
}

void StreamPlaybackSource::set_loop_count(int n) {
    engine_->set_loop_count(n);
}

uint64_t StreamPlaybackSource::read_frames(void* buffer, uint64_t frame_count,
                                           uint64_t /*start_frame*/) {
    // 接口完整性：渲染循环不走 read_frames（走 read_available），此处顺序取帧
    return engine_->drain(buffer, frame_count);
}

void StreamPlaybackSource::free() {
    engine_.reset();
}

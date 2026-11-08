// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "data/sources/pcm_audio_data.h"
#include <cstring>

PCMAudioData::PCMAudioData(const void* data, uint64_t data_size,
                           const SDL_AudioSpec& spec) {
    if (!data || data_size == 0) {
        is_valid_ = false;
        return;
    }

    audio_spec_ = spec;
    total_frames_ = data_size / ((SDL_AUDIO_BITSIZE(spec.format) / 8) * spec.channels);

    const auto* bytes = static_cast<const uint8_t*>(data);
    audio_data_.assign(bytes, bytes + data_size);
    is_valid_ = true;
}

std::unique_ptr<PCMAudioData> PCMAudioData::create_from_existing(
    void* data, uint64_t data_size, const SDL_AudioSpec& spec) {

    auto result = std::unique_ptr<PCMAudioData>(new PCMAudioData());
    if (!data || data_size == 0) {
        result->is_valid_ = false;
        return result;
    }

    result->audio_spec_ = spec;
    result->total_frames_ = data_size /
        ((SDL_AUDIO_BITSIZE(spec.format) / 8) * spec.channels);
    result->audio_data_.resize(data_size);

    auto* bytes = static_cast<uint8_t*>(data);
    result->audio_data_.assign(bytes, bytes + data_size);
    result->is_valid_ = true;

    return result;
}

SDL_AudioSpec PCMAudioData::get_audio_spec() const {
    return audio_spec_;
}

uint64_t PCMAudioData::get_total_frames() const {
    return total_frames_;
}

uint64_t PCMAudioData::read_frames(void* buffer, uint64_t frame_count,
                                    uint64_t start_frame) {
    if (!is_valid_ || !buffer || frame_count == 0) {
        return 0;
    }

    int bytes_per_frame = get_bytes_per_frame();
    if (bytes_per_frame <= 0) {
        return 0;
    }

    uint64_t byte_offset = start_frame * bytes_per_frame;
    if (byte_offset >= audio_data_.size()) {
        return 0;
    }

    uint64_t bytes_to_read = frame_count * bytes_per_frame;
    if (byte_offset + bytes_to_read > audio_data_.size()) {
        bytes_to_read = audio_data_.size() - byte_offset;
    }

    uint64_t frames_to_read = bytes_to_read / bytes_per_frame;
    std::memcpy(buffer, audio_data_.data() + byte_offset, frames_to_read * bytes_per_frame);

    return frames_to_read;
}

bool PCMAudioData::is_valid() const {
    return is_valid_ && !audio_data_.empty();
}

int PCMAudioData::get_duration_ms() const {
    return frames_to_ms(total_frames_);
}

void PCMAudioData::free() {
    audio_data_.clear();
    audio_data_.shrink_to_fit();
    is_valid_ = false;
    total_frames_ = 0;
}

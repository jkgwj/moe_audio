// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "data/sources/network_stream_audio.h"
#include <cstring>

NetworkStreamAudio::NetworkStreamAudio() = default;

NetworkStreamAudio::~NetworkStreamAudio() {
    free();
}

std::unique_ptr<StreamAudioData> NetworkStreamAudio::clone() const {
    auto copy = std::make_unique<NetworkStreamAudio>();
    copy->init(audio_spec_, output_spec_);
    return copy;
}

bool NetworkStreamAudio::init(const SDL_AudioSpec& spec,
                               const SDL_AudioSpec& output_spec) {
    audio_spec_ = spec;
    output_spec_ = output_spec;

    // 环形缓冲区: 2 秒的音频数据
    int bytes_per_frame = (SDL_AUDIO_BITSIZE(spec.format) / 8) * spec.channels;
    ring_capacity_ = spec.freq * bytes_per_frame * 2;
    ring_buffer_.resize(ring_capacity_);
    ring_read_pos_ = 0;
    ring_write_pos_ = 0;

    is_valid_ = true;
    return true;
}

uint64_t NetworkStreamAudio::push_data(const void* data, uint64_t size) {
    if (!is_valid_ || !data || size == 0) return 0;

    std::lock_guard<std::mutex> lock(buffer_mutex_);

    // 计算可用空间
    uint64_t used;
    if (ring_write_pos_ >= ring_read_pos_) {
        used = ring_write_pos_ - ring_read_pos_;
    } else {
        used = ring_capacity_ - ring_read_pos_ + ring_write_pos_;
    }
    uint64_t space = ring_capacity_ - used - 1; // 保留 1 字节防止读写位置重叠

    uint64_t to_write = (size < space) ? size : space;
    if (to_write == 0) return 0;

    const auto* src = static_cast<const uint8_t*>(data);
    uint64_t first_part = ring_capacity_ - ring_write_pos_;
    if (first_part >= to_write) {
        std::memcpy(ring_buffer_.data() + ring_write_pos_, src, to_write);
    } else {
        std::memcpy(ring_buffer_.data() + ring_write_pos_, src, first_part);
        std::memcpy(ring_buffer_.data(), src + first_part, to_write - first_part);
    }
    ring_write_pos_ = (ring_write_pos_ + to_write) % ring_capacity_;
    return to_write;
}

void NetworkStreamAudio::mark_eof() {
    eof_signaled_ = true;
}

void NetworkStreamAudio::set_underrun_callback(UnderrunCallback cb) {
    underrun_callback_ = std::move(cb);
}

bool NetworkStreamAudio::open(int target_rate) {
    (void)target_rate;  // 网络流按 init 时的原生格式，不重采样
    eof_signaled_ = false;
    eof_consumed_ = false;
    current_frame_ = 0;
    ring_read_pos_ = 0;
    ring_write_pos_ = 0;
    return true;
}

void NetworkStreamAudio::close() {
    eof_signaled_ = true;
    eof_consumed_ = true;
}

bool NetworkStreamAudio::is_eof() const {
    if (!eof_signaled_) return false;

    std::lock_guard<std::mutex> lock(const_cast<NetworkStreamAudio*>(this)->buffer_mutex_);
    return ring_read_pos_ == ring_write_pos_;
}

int64_t NetworkStreamAudio::seek_frame(uint64_t frame) {
    // 网络流不支持 seek
    (void)frame;
    return -1;
}

SDL_AudioSpec NetworkStreamAudio::get_audio_spec() const {
    return output_spec_;
}

uint64_t NetworkStreamAudio::get_total_frames() const {
    return 0; // 网络流长度未知
}

uint64_t NetworkStreamAudio::read_frames(void* buffer, uint64_t frame_count,
                                          uint64_t /*start_frame*/) {
    if (!is_valid_ || !buffer || frame_count == 0) return 0;

    int bytes_per_frame = get_bytes_per_frame();
    if (bytes_per_frame <= 0) return 0;

    uint64_t bytes_needed = frame_count * bytes_per_frame;

    std::lock_guard<std::mutex> lock(buffer_mutex_);

    // 计算可用数据量
    uint64_t available;
    if (ring_write_pos_ >= ring_read_pos_) {
        available = ring_write_pos_ - ring_read_pos_;
    } else {
        available = ring_capacity_ - ring_read_pos_ + ring_write_pos_;
    }

    if (available == 0 && eof_signaled_) {
        eof_consumed_ = true;
        return 0;
    }

    if (available == 0) {
        // 缓冲区空但未 EOF — 欠载
        if (underrun_callback_) {
            underrun_callback_();
        }
        return 0;
    }

    uint64_t to_read = (bytes_needed < available) ? bytes_needed : available;
    auto* dst = static_cast<uint8_t*>(buffer);

    uint64_t first_part = ring_capacity_ - ring_read_pos_;
    if (first_part >= to_read) {
        std::memcpy(dst, ring_buffer_.data() + ring_read_pos_, to_read);
    } else {
        std::memcpy(dst, ring_buffer_.data() + ring_read_pos_, first_part);
        std::memcpy(dst + first_part, ring_buffer_.data(), to_read - first_part);
    }
    ring_read_pos_ = (ring_read_pos_ + to_read) % ring_capacity_;

    uint64_t frames_read = to_read / bytes_per_frame;
    current_frame_ += frames_read;
    return frames_read;
}

bool NetworkStreamAudio::is_valid() const {
    return is_valid_;
}

int NetworkStreamAudio::get_duration_ms() const {
    return 0; // 未知
}

void NetworkStreamAudio::free() {
    close();
    ring_buffer_.clear();
    ring_buffer_.shrink_to_fit();
    is_valid_ = false;
}

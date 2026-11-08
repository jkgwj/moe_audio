// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "engine/effects/echo_effect.h"
#include <algorithm>
#include <cmath>

EchoEffect::EchoEffect(float delay_ms, float decay)
    : delay_ms_(delay_ms), decay_(decay) {}

void EchoEffect::set_delay(float delay_ms) {
    delay_ms_ = delay_ms;
    delay_samples_ = static_cast<int>(sample_rate_ * delay_ms_ / 1000.0f);
    if (delay_samples_ < 1) delay_samples_ = 1;
    delay_buffer_.assign(delay_samples_, 0.0f);
    write_pos_ = 0;
}

void EchoEffect::set_decay(float decay) {
    decay_ = std::clamp(decay, 0.0f, 1.0f);
}

void EchoEffect::process(float* buffer, int frames, int channels,
                         int sample_rate) {
    if (!buffer || frames <= 0) return;

    // 采样率变化时重新分配缓冲
    if (sample_rate != sample_rate_) {
        sample_rate_ = sample_rate;
        delay_samples_ = static_cast<int>(sample_rate_ * delay_ms_ / 1000.0f);
        if (delay_samples_ < 1) delay_samples_ = 1;
        delay_buffer_.assign(delay_samples_ * channels, 0.0f);
        write_pos_ = 0;
    }

    int total_samples = frames * channels;

    for (int i = 0; i < total_samples; ++i) {
        float input = buffer[i];
        int read_pos = write_pos_ - delay_samples_ * channels;
        if (read_pos < 0) read_pos += static_cast<int>(delay_buffer_.size());

        // 输出 = 输入 + 衰减后的延迟信号
        float delayed = delay_buffer_[read_pos];
        buffer[i] = input + delayed * decay_;

        // 写入延迟缓冲 (反馈: 新值存入以供后续衰减)
        delay_buffer_[write_pos_] = input + delayed * decay_ * 0.7f;

        write_pos_ = (write_pos_ + 1) % delay_buffer_.size();
    }
}

void EchoEffect::reset() {
    std::fill(delay_buffer_.begin(), delay_buffer_.end(), 0.0f);
    write_pos_ = 0;
}

void EchoEffect::set_enabled(bool enabled) { enabled_ = enabled; }
bool EchoEffect::is_enabled() const { return enabled_; }

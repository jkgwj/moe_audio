// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "engine/effects/pitch_effect.h"
#include <algorithm>
#include <cmath>

PitchEffect::PitchEffect(float semitones) : semitones_(semitones) {
    ratio_ = std::pow(2.0f, semitones_ / 12.0f);
}

void PitchEffect::set_semitones(float semitones) {
    semitones_ = semitones;
    ratio_ = std::pow(2.0f, semitones_ / 12.0f);
    read_pos_ = 0.0f;
}

// 4-point Hermite cubic interpolation (per-channel)
// y0,y1,y2,y3 = 4 consecutive sample values of the same channel
// t = fractional position between y1 and y2 (0~1)
static inline float cubic_hermite(float y0, float y1, float y2, float y3, float t) {
    float c0 = y1;
    float c1 = 0.5f * (y2 - y0);
    float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

void PitchEffect::process(float* buffer, int frames, int channels,
                          int /*sample_rate*/) {
    if (!buffer || frames <= 0 || ratio_ <= 0.0f) return;
    if (ratio_ == 1.0f) return;

    int total_samples = frames * channels;
    int total_frames  = frames;

    // 缓存输入
    temp_buffer_.assign(buffer, buffer + total_samples);

    int out_idx = 0;
    float pos   = read_pos_;   // 输入采样位置 (连续, 跨声道)

    // 至少需要当前帧和下一帧做插值, 否则退出填静音
    while (pos < total_samples - channels && out_idx < total_samples) {
        int   src_frame = static_cast<int>(pos / channels);
        float frac      = (pos / channels) - src_frame;
        int   base      = src_frame * channels;

        if (src_frame >= 1 && src_frame + 2 < total_frames) {
            // — 完整四点三次 Hermite 插值 —
            for (int ch = 0; ch < channels; ++ch) {
                float y0 = temp_buffer_[base - channels + ch];
                float y1 = temp_buffer_[base + ch];
                float y2 = temp_buffer_[base + channels + ch];
                float y3 = temp_buffer_[base + channels * 2 + ch];
                buffer[out_idx + ch] = cubic_hermite(y0, y1, y2, y3, frac);
            }
        } else {
            // — 边界处降级为线性插值 —
            for (int ch = 0; ch < channels; ++ch) {
                float a = temp_buffer_[base + ch];
                float b = temp_buffer_[base + channels + ch];
                buffer[out_idx + ch] = a + (b - a) * frac;
            }
        }

        out_idx += channels;
        pos += channels * ratio_;
    }

    // 输入耗尽, 剩余输出填静音
    for (int i = out_idx; i < total_samples; ++i) {
        buffer[i] = 0.0f;
    }

    // 保存跨 buffer 状态
    read_pos_ = pos - total_samples;
    if (read_pos_ < 0.0f) read_pos_ = 0.0f;
}

void PitchEffect::reset() {
    read_pos_ = 0.0f;
}

void PitchEffect::set_enabled(bool enabled) { enabled_ = enabled; }
bool PitchEffect::is_enabled() const { return enabled_; }

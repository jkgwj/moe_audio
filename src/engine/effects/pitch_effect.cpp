#include "effects/pitch_effect.h"
#include <algorithm>
#include <cmath>

PitchEffect::PitchEffect(float semitones) : semitones_(semitones) {
    // 半音转频率比: ratio = 2^(semitones/12)
    ratio_ = std::pow(2.0f, semitones_ / 12.0f);
}

void PitchEffect::set_semitones(float semitones) {
    semitones_ = semitones;
    ratio_ = std::pow(2.0f, semitones_ / 12.0f);
    read_pos_ = 0.0f;
}

void PitchEffect::process(float* buffer, int frames, int channels,
                          int /*sample_rate*/) {
    if (!buffer || frames <= 0 || ratio_ <= 0.0f) return;
    if (ratio_ == 1.0f) return;  // 无变调，直接跳过

    // 缓存输入，然后根据 ratio 重采样写入输出
    int total_samples = frames * channels;
    temp_buffer_.assign(buffer, buffer + total_samples);

    int out_idx = 0;
    float pos = read_pos_;

    while (pos < total_samples - channels && out_idx < total_samples) {
        int base = static_cast<int>(pos);
        float frac = pos - base;

        // 确保 base 对齐到声道边界
        base = (base / channels) * channels;
        if (base + channels < total_samples) {
            for (int ch = 0; ch < channels; ++ch) {
                float a = temp_buffer_[base + ch];
                float b = temp_buffer_[base + channels + ch];
                buffer[out_idx + ch] = a + (b - a) * frac;
            }
        } else {
            for (int ch = 0; ch < channels; ++ch) {
                buffer[out_idx + ch] = temp_buffer_[base + ch];
            }
        }

        out_idx += channels;
        pos += channels * ratio_;
    }

    // 剩余部分填静音
    for (int i = out_idx; i < total_samples; ++i) {
        buffer[i] = 0.0f;
    }

    read_pos_ = pos - total_samples;
    if (read_pos_ < 0.0f) read_pos_ = 0.0f;
}

void PitchEffect::reset() {
    read_pos_ = 0.0f;
}

void PitchEffect::set_enabled(bool enabled) { enabled_ = enabled; }
bool PitchEffect::is_enabled() const { return enabled_; }

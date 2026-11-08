// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "engine/effects/lowpass_effect.h"
#include <algorithm>
#include <cmath>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

LowpassEffect::LowpassEffect(float cutoff_freq) : cutoff_freq_(cutoff_freq) {}

void LowpassEffect::set_cutoff(float cutoff_freq) {
    cutoff_freq_ = cutoff_freq;
    update_coefficient();
}

void LowpassEffect::update_coefficient() {
    if (sample_rate_ <= 0 || cutoff_freq_ <= 0.0f) {
        alpha_ = 0.0f;
        return;
    }
    float dt = 1.0f / sample_rate_;
    float rc = 1.0f / (2.0f * static_cast<float>(M_PI) * cutoff_freq_);
    alpha_ = dt / (rc + dt);
    if (alpha_ > 1.0f) alpha_ = 1.0f;
    if (alpha_ < 0.0f) alpha_ = 0.0f;
}

void LowpassEffect::process(float* buffer, int frames, int channels,
                            int sample_rate) {
    if (!buffer || frames <= 0) return;

    if (sample_rate != sample_rate_) {
        sample_rate_ = sample_rate;
        update_coefficient();
    }

    // y[n] = y[n-1] + alpha * (x[n] - y[n-1])
    for (int f = 0; f < frames; ++f) {
        for (int ch = 0; ch < channels; ++ch) {
            int idx = f * channels + ch;
            float& prev = (ch == 0) ? prev_out_ : prev_out_r_;
            prev = prev + alpha_ * (buffer[idx] - prev);
            buffer[idx] = prev;
        }
    }
}

void LowpassEffect::reset() {
    prev_out_ = 0.0f;
    prev_out_r_ = 0.0f;
}

void LowpassEffect::set_enabled(bool enabled) { enabled_ = enabled; }
bool LowpassEffect::is_enabled() const { return enabled_; }

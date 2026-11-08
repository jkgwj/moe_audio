// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "engine/effects/highpass_effect.h"
#include <algorithm>
#include <cmath>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

HighpassEffect::HighpassEffect(float cutoff_freq) : cutoff_freq_(cutoff_freq) {}

void HighpassEffect::set_cutoff(float cutoff_freq) {
    cutoff_freq_ = cutoff_freq;
    update_coefficient();
}

void HighpassEffect::update_coefficient() {
    if (sample_rate_ <= 0 || cutoff_freq_ <= 0.0f) {
        alpha_ = 0.0f;
        return;
    }
    float dt = 1.0f / sample_rate_;
    float rc = 1.0f / (2.0f * static_cast<float>(M_PI) * cutoff_freq_);
    alpha_ = rc / (rc + dt);
    if (alpha_ > 1.0f) alpha_ = 1.0f;
    if (alpha_ < 0.0f) alpha_ = 0.0f;
}

void HighpassEffect::process(float* buffer, int frames, int channels,
                             int sample_rate) {
    if (!buffer || frames <= 0) return;

    if (sample_rate != sample_rate_) {
        sample_rate_ = sample_rate;
        update_coefficient();
    }

    // y[n] = alpha * (y[n-1] + x[n] - x[n-1])
    for (int f = 0; f < frames; ++f) {
        for (int ch = 0; ch < channels; ++ch) {
            int idx = f * channels + ch;
            float& pIn = (ch == 0) ? prev_in_ : prev_in_r_;
            float& pOut = (ch == 0) ? prev_out_ : prev_out_r_;

            float x = buffer[idx];
            float y = alpha_ * (pOut + x - pIn);
            pIn = x;
            pOut = y;
            buffer[idx] = y;
        }
    }
}

void HighpassEffect::reset() {
    prev_in_ = 0.0f;
    prev_out_ = 0.0f;
    prev_in_r_ = 0.0f;
    prev_out_r_ = 0.0f;
}

void HighpassEffect::set_enabled(bool enabled) { enabled_ = enabled; }
bool HighpassEffect::is_enabled() const { return enabled_; }

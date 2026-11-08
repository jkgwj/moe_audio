// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "engine/effects/fade_out_effect.h"
#include <algorithm>

FadeOutEffect::FadeOutEffect(int duration_ms, float start_volume,
                             float target_volume)
    : duration_ms_(duration_ms), start_volume_(start_volume),
      target_volume_(target_volume) {}

void FadeOutEffect::set_duration(int duration_ms) {
    duration_ms_ = duration_ms;
    total_frames_ = 0;
    done_ = false;
}

void FadeOutEffect::set_volume_range(float start_vol, float target_vol) {
    start_volume_ = start_vol;
    target_volume_ = target_vol;
}

void FadeOutEffect::process(float* buffer, int frames, int channels,
                            int sample_rate) {
    if (!buffer || frames <= 0 || done_) return;

    if (total_frames_ == 0) {
        total_frames_ = static_cast<uint64_t>(sample_rate) *
                        duration_ms_ / 1000;
        if (total_frames_ == 0) total_frames_ = 1;
    }

    for (int f = 0; f < frames; ++f) {
        float progress = static_cast<float>(elapsed_frames_) / total_frames_;
        if (progress > 1.0f) progress = 1.0f;

        float gain = start_volume_ +
            (target_volume_ - start_volume_) * progress;

        for (int ch = 0; ch < channels; ++ch) {
            buffer[f * channels + ch] *= gain;
        }

        elapsed_frames_++;
    }

    if (elapsed_frames_ >= total_frames_) {
        done_ = true;
        if (!callback_fired_ && on_done_) {
            callback_fired_ = true;
            on_done_();
        }
    }
}

void FadeOutEffect::reset() {
    elapsed_frames_ = 0;
    done_ = false;
    callback_fired_ = false;
}

void FadeOutEffect::set_enabled(bool enabled) { enabled_ = enabled; }
bool FadeOutEffect::is_enabled() const { return enabled_; }

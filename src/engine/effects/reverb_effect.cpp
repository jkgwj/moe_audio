// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "engine/effects/reverb_effect.h"
#include <algorithm>
#include <cmath>

static const int comb_tuning[] = { 1116, 1188, 1277, 1356 };
static const int allpass_tuning[] = { 556, 441 };

ReverbEffect::ReverbEffect(float room_size, float damping,
                           float wet, float dry)
    : room_size_(room_size), damping_(damping), wet_(wet), dry_(dry) {}

void ReverbEffect::set_room_size(float size) {
    room_size_ = std::clamp(size, 0.0f, 1.0f);
    update_params();
}
void ReverbEffect::set_damping(float d) {
    damping_ = std::clamp(d, 0.0f, 1.0f);
    update_params();
}
void ReverbEffect::set_wet(float w) { wet_ = std::clamp(w, 0.0f, 1.0f); }
void ReverbEffect::set_dry(float d) { dry_ = std::clamp(d, 0.0f, 1.0f); }

void ReverbEffect::update_params() {
    float size_factor = 0.5f + room_size_ * 1.5f;
    for (int i = 0; i < 4; ++i) {
        combs_[i].bufsize = static_cast<int>(comb_tuning[i] *
            size_factor * sample_rate_ / 44100.0f);
        if (combs_[i].bufsize < 1) combs_[i].bufsize = 1;
        combs_[i].buffer.assign(combs_[i].bufsize, 0.0f);
        combs_[i].idx = 0;
        combs_[i].feedback = 0.7f + room_size_ * 0.2f;
        combs_[i].damp1 = damping_;
        combs_[i].damp2 = 1.0f - damping_;
    }
    for (int i = 0; i < 2; ++i) {
        allpasses_[i].bufsize = static_cast<int>(allpass_tuning[i] *
            size_factor * sample_rate_ / 44100.0f);
        if (allpasses_[i].bufsize < 1) allpasses_[i].bufsize = 1;
        allpasses_[i].buffer.assign(allpasses_[i].bufsize, 0.0f);
        allpasses_[i].idx = 0;
    }
}

void ReverbEffect::process(float* buffer, int frames, int channels,
                           int sample_rate) {
    if (!buffer || frames <= 0) return;

    if (sample_rate != sample_rate_) {
        sample_rate_ = sample_rate;
        update_params();
    }

    // 处理第一个声道 (混响在单声道上计算，结果扩展到所有声道)
    for (int f = 0; f < frames; ++f) {
        float input = buffer[f * channels];  // 取左声道作为输入

        // 4 个并行梳状滤波器
        float comb_sum = 0.0f;
        for (int c = 0; c < 4; ++c) {
            auto& comb = combs_[c];
            float delayed = comb.buffer[comb.idx];
            // 低通阻尼
            comb.last = delayed * comb.damp2 + comb.last * comb.damp1;
            // 写入: 输入 + 反馈
            comb.buffer[comb.idx] = input + comb.last * comb.feedback;
            comb.idx = (comb.idx + 1) % comb.bufsize;
            comb_sum += comb.last;
        }

        // 2 个串联全通滤波器
        float ap_out = comb_sum;
        for (int a = 0; a < 2; ++a) {
            auto& ap = allpasses_[a];
            float delayed = ap.buffer[ap.idx];
            ap.buffer[ap.idx] = ap_out + delayed * 0.5f;
            ap.idx = (ap.idx + 1) % ap.bufsize;
            ap_out = delayed - ap_out * 0.5f;
        }

        // 干湿混合
        float output = input * dry_ + ap_out * wet_;
        output = std::clamp(output, -1.0f, 1.0f);

        for (int ch = 0; ch < channels; ++ch) {
            buffer[f * channels + ch] = output;
        }
    }
}

void ReverbEffect::reset() {
    for (int i = 0; i < 4; ++i) {
        std::fill(combs_[i].buffer.begin(), combs_[i].buffer.end(), 0.0f);
        combs_[i].idx = 0;
        combs_[i].last = 0.0f;
    }
    for (int i = 0; i < 2; ++i) {
        std::fill(allpasses_[i].buffer.begin(), allpasses_[i].buffer.end(), 0.0f);
        allpasses_[i].idx = 0;
    }
}

void ReverbEffect::set_enabled(bool enabled) { enabled_ = enabled; }
bool ReverbEffect::is_enabled() const { return enabled_; }

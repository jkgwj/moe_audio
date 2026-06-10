#pragma once
#include "audio_effect.h"

// 低通滤波: 一阶 IIR (one-pole)
class LowpassEffect : public AudioEffect {
public:
    // cutoff_freq: 截止频率 (Hz)
    LowpassEffect(float cutoff_freq = 5000.0f);

    void set_cutoff(float cutoff_freq);

    void process(float* buffer, int frames, int channels, int sample_rate) override;
    void reset() override;
    void set_enabled(bool enabled) override;
    bool is_enabled() const override;

private:
    float cutoff_freq_ = 5000.0f;
    bool enabled_ = true;

    float prev_out_ = 0.0f;  // per-channel state, simplified for mono
    float prev_out_r_ = 0.0f;
    float alpha_ = 0.0f;
    int sample_rate_ = 0;

    void update_coefficient();
};

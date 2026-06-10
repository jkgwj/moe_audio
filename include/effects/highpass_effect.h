#pragma once
#include "audio_effect.h"

// 高通滤波: 一阶 IIR (one-pole)
class HighpassEffect : public AudioEffect {
public:
    // cutoff_freq: 截止频率 (Hz)
    HighpassEffect(float cutoff_freq = 500.0f);

    void set_cutoff(float cutoff_freq);

    void process(float* buffer, int frames, int channels, int sample_rate) override;
    void reset() override;
    void set_enabled(bool enabled) override;
    bool is_enabled() const override;

private:
    float cutoff_freq_ = 500.0f;
    bool enabled_ = true;

    float prev_in_ = 0.0f;
    float prev_out_ = 0.0f;
    float prev_in_r_ = 0.0f;
    float prev_out_r_ = 0.0f;
    float alpha_ = 0.0f;
    int sample_rate_ = 0;

    void update_coefficient();
};

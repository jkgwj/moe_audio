#pragma once
#include "audio_effect.h"
#include <vector>

// 变调效果: 时域重采样 (线性插值)
class PitchEffect : public AudioEffect {
public:
    // semitones: 变调量 (半音), 正=升调, 负=降调, 0=不变
    PitchEffect(float semitones = 0.0f);

    void set_semitones(float semitones);

    void process(float* buffer, int frames, int channels, int sample_rate) override;
    void reset() override;
    void set_enabled(bool enabled) override;
    bool is_enabled() const override;

private:
    float semitones_ = 0.0f;
    bool enabled_ = true;

    std::vector<float> temp_buffer_;
    float read_pos_ = 0.0f;
    float ratio_ = 1.0f;
};

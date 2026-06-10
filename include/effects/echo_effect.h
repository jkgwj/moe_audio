#pragma once
#include "audio_effect.h"
#include <vector>

// 回声效果: 延迟线 + 反馈衰减
class EchoEffect : public AudioEffect {
public:
    // delay_ms: 延迟时间 (毫秒)
    // decay: 反馈衰减系数 (0.0~1.0, 越大回声越持久)
    EchoEffect(float delay_ms = 300.0f, float decay = 0.4f);

    void set_delay(float delay_ms);
    void set_decay(float decay);

    void process(float* buffer, int frames, int channels, int sample_rate) override;
    void reset() override;
    void set_enabled(bool enabled) override;
    bool is_enabled() const override;

private:
    float delay_ms_ = 300.0f;
    float decay_ = 0.4f;
    bool enabled_ = true;

    std::vector<float> delay_buffer_;
    int delay_samples_ = 0;
    int write_pos_ = 0;
    int sample_rate_ = 0;
};

#pragma once
#include "audio_effect.h"
#include <vector>

// 混响效果: 4 个梳状滤波器 + 2 个全通滤波器 (Schroeder 结构)
class ReverbEffect : public AudioEffect {
public:
    // room_size: 房间大小 (0.0~1.0, 越大延迟越长)
    // damping: 高频衰减 (0.0~1.0)
    // wet: 湿信号电平 (0.0~1.0)
    // dry: 干信号电平 (0.0~1.0)
    ReverbEffect(float room_size = 0.5f, float damping = 0.5f,
                 float wet = 0.3f, float dry = 0.7f);

    void set_room_size(float size);
    void set_damping(float damping);
    void set_wet(float wet);
    void set_dry(float dry);

    void process(float* buffer, int frames, int channels, int sample_rate) override;
    void reset() override;
    void set_enabled(bool enabled) override;
    bool is_enabled() const override;

private:
    float room_size_ = 0.5f;
    float damping_ = 0.5f;
    float wet_ = 0.3f;
    float dry_ = 0.7f;
    bool enabled_ = true;

    // 4 个梳状滤波器
    struct CombFilter {
        std::vector<float> buffer;
        int bufsize = 0;
        int idx = 0;
        float feedback = 0.0f;
        float damp1 = 0.0f;
        float damp2 = 0.0f;
        float last = 0.0f;
    };
    CombFilter combs_[4];

    // 2 个全通滤波器
    struct AllPassFilter {
        std::vector<float> buffer;
        int bufsize = 0;
        int idx = 0;
    };
    AllPassFilter allpasses_[2];

    int sample_rate_ = 0;

    void update_params();
};

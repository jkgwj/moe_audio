#pragma once
#include "audio_effect.h"

// 缓入效果: 音量从 0.0 线性增加到 1.0
class FadeInEffect : public AudioEffect {
public:
    // duration_ms: 缓入持续时间 (毫秒)
    // start_volume: 起始音量 (默认 0.0)
    // target_volume: 目标音量 (默认 1.0)
    FadeInEffect(int duration_ms = 500, float start_volume = 0.0f,
                 float target_volume = 1.0f);

    void set_duration(int duration_ms);
    void set_volume_range(float start_vol, float target_vol);

    void process(float* buffer, int frames, int channels, int sample_rate) override;
    void reset() override;
    void set_enabled(bool enabled) override;
    bool is_enabled() const override;

    // 查询是否已完成缓入
    bool is_done() const { return done_; }

private:
    int duration_ms_ = 500;
    float start_volume_ = 0.0f;
    float target_volume_ = 1.0f;
    bool enabled_ = true;
    bool done_ = false;

    uint64_t elapsed_frames_ = 0;
    uint64_t total_frames_ = 0;     // 总帧数 (基于 duration_ms 计算)
};

#pragma once
#include "audio_effect.h"
#include <functional>

// 缓出效果: 音量从 1.0 线性减少到 0.0
// 淡出完成后触发 on_done 回调 (用于自动暂停/停止)
class FadeOutEffect : public AudioEffect {
public:
    using DoneCallback = std::function<void()>;

    // duration_ms: 缓出持续时间 (毫秒)
    // start_volume: 起始音量 (默认 1.0)
    // target_volume: 目标音量 (默认 0.0)
    FadeOutEffect(int duration_ms = 500, float start_volume = 1.0f,
                  float target_volume = 0.0f);

    void set_duration(int duration_ms);
    void set_volume_range(float start_vol, float target_vol);
    void set_done_callback(DoneCallback cb) { on_done_ = std::move(cb); }

    void process(float* buffer, int frames, int channels, int sample_rate) override;
    void reset() override;
    void set_enabled(bool enabled) override;
    bool is_enabled() const override;

    // 查询是否已完成缓出
    bool is_done() const { return done_; }

private:
    int duration_ms_ = 500;
    float start_volume_ = 1.0f;
    float target_volume_ = 0.0f;
    bool enabled_ = true;
    bool done_ = false;
    bool callback_fired_ = false;

    uint64_t elapsed_frames_ = 0;
    uint64_t total_frames_ = 0;

    DoneCallback on_done_;
};

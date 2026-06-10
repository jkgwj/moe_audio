#pragma once
#include "audio_effect.h"
#include <vector>
#include <memory>

// 效果链: 按顺序依次应用多个 AudioEffect
// EffectChain 本身也是 AudioEffect，可嵌套
class EffectChain : public AudioEffect {
public:
    EffectChain() = default;
    ~EffectChain() override = default;

    // 添加效果 (添加顺序即执行顺序)
    void add_effect(std::unique_ptr<AudioEffect> effect);

    // 移除指定位置的效果
    void remove_effect(int index);

    // 清空所有效果
    void clear();

    // 移除已完成的效果 (is_done() == true)，保留未完成的
    void remove_completed();

    // 获取效果数量
    int count() const { return static_cast<int>(effects_.size()); }

    // AudioEffect 接口
    void process(float* buffer, int frames, int channels, int sample_rate) override;
    void reset() override;
    void set_enabled(bool enabled) override;
    bool is_enabled() const override;

private:
    std::vector<std::unique_ptr<AudioEffect>> effects_;
    bool enabled_ = true;
};

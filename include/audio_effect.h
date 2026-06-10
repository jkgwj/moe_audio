#pragma once
#include <cstdint>

// 音频效果抽象基类
// 所有效果 (回声、混响、滤波等) 继承此类
// process() 对音频帧做原地修改
class AudioEffect {
public:
    virtual ~AudioEffect() = default;

    // 处理音频帧 (原地修改)
    // buffer: F32 交织格式，范围 [-1.0, 1.0]
    // frames: 帧数
    // channels: 声道数
    // sample_rate: 采样率
    virtual void process(float* buffer, int frames, int channels,
                         int sample_rate) = 0;

    // 重置效果内部状态 (播放停止/重新开始时调用)
    virtual void reset() = 0;

    // 查询效果是否已完成 (如淡入淡出结束)
    // 完成的效果可被引擎安全移除
    virtual bool is_done() const { return false; }

    // Bypass 开关 (禁用时不处理音频，直接透传)
    virtual void set_enabled(bool enabled) = 0;
    virtual bool is_enabled() const = 0;
};

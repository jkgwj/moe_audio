#pragma once
#include "audio_effect.h"
#include <vector>
#include <memory>

// ========================================================================
// EffectChain — 音频效果链
//
// 用于组合多个音频特效，按照添加顺序串行执行处理逻辑。
// 本身继承自 AudioEffect 抽象基类，支持多层嵌套组合使用。
// 提供音效增删、清空、自动移除已完成特效等管理能力，
// 同时实现音效基类的启用控制、状态重置、音频处理等标准接口。
// ========================================================================
class EffectChain : public AudioEffect {
public:
    /**
     * @brief 默认构造函数
     */
    EffectChain() = default;

    /**
     * @brief 析构函数
     */
    ~EffectChain() override = default;

    /**
     * @brief 向效果链末尾添加音频特效
     * 特效执行顺序与添加顺序保持一致
     * @param effect 音效对象独占智能指针
     */
    void add_effect(std::unique_ptr<AudioEffect> effect);

    /**
     * @brief 根据索引移除指定位置的音效
     * @param index 目标音效在队列中的索引
     */
    void remove_effect(int index);

    /**
     * @brief 清空效果链内所有音频特效
     */
    void clear();

    /**
     * @brief 自动移除所有已执行完成的音效
     * 依据音效 is_done() 接口判断，仅保留未完成的特效
     */
    void remove_completed();

    /**
     * @brief 获取当前效果链内的音效总数
     * @return 音效数量
     */
    int count() const { return static_cast<int>(effects_.size()); }

    /**
     * @brief 按顺序执行链内所有音效处理逻辑
     * @param buffer 浮点型交织音频缓冲区，采样值范围 [-1.0, 1.0]
     * @param frames 待处理音频帧数
     * @param channels 音频声道数量
     * @param sample_rate 音频采样率
     */
    void process(float* buffer, int frames, int channels, int sample_rate) override;

    /**
     * @brief 重置链内所有音效的内部状态
     * 音频停止播放、重新开始时由引擎调用
     */
    void reset() override;

    /**
     * @brief 整体开启或关闭效果链
     * @param enabled true 启用整条效果链，false 禁用（音频直接透传）
     */
    void set_enabled(bool enabled) override;

    /**
     * @brief 查询效果链当前启用状态
     * @return 已启用返回 true，禁用返回 false
     */
    bool is_enabled() const override;

private:
    std::vector<std::unique_ptr<AudioEffect>> effects_;  // 音效对象列表，按顺序执行
    bool enabled_ = true;                                // 效果链全局启用标记
};
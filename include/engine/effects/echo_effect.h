/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "engine/audio_effect.h"
#include <vector>

// ========================================================================
// EchoEffect — 回声音频效果
//
// 基于延迟线 + 反馈衰减实现回声效果，可自由调节延迟时长与衰减系数。
// 支持开关控制，处理过程中维护循环延迟缓冲区完成音效叠加。
// ========================================================================
class EchoEffect : public AudioEffect {
public:
    /**
     * @brief 构造回声效果器
     * @param delay_ms 回声延迟时长，单位毫秒，默认 300ms
     * @param decay 反馈衰减系数，取值范围 0.0 ~ 1.0，数值越大回声持续越久，默认 0.4
     */
    EchoEffect(float delay_ms = 300.0f, float decay = 0.4f);

    /**
     * @brief 设置回声延迟时长
     * @param delay_ms 新的延迟时间，单位毫秒
     */
    void set_delay(float delay_ms);

    /**
     * @brief 设置回声反馈衰减系数
     * @param decay 新的衰减系数，取值范围 0.0 ~ 1.0
     */
    void set_decay(float decay);

    /**
     * @brief 对音频数据执行回声处理
     * @param buffer 浮点型音频数据缓冲区
     * @param frames 待处理音频帧数
     * @param channels 音频声道数
     * @param sample_rate 音频采样率
     */
    void process(float* buffer, int frames, int channels, int sample_rate) override;

    /**
     * @brief 重置延迟缓冲区与读写状态
     */
    void reset() override;

    /**
     * @brief 开启/关闭当前音效
     * @param enabled 启用标记，true 启用，false 禁用
     */
    void set_enabled(bool enabled) override;

    /**
     * @brief 查询音效当前启用状态
     * @return 已启用返回 true，禁用返回 false
     */
    bool is_enabled() const override;

private:
    float delay_ms_ = 300.0f;     // 回声延迟时长(毫秒)
    float decay_ = 0.4f;          // 反馈衰减系数
    bool enabled_ = true;         // 音效启用标记
    std::vector<float> delay_buffer_; // 延迟数据缓冲区
    int delay_samples_ = 0;       // 延迟对应的采样点数量
    int write_pos_ = 0;           // 延迟缓冲区写入位置
    int sample_rate_ = 0;         // 当前音频采样率
};

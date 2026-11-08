/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "engine/audio_effect.h"
#include <vector>

// ========================================================================
// PitchEffect — 音频变调效果
//
// 基于时域重采样 + 线性插值实现半音变调，支持升调、降调与原音。
// 通过改变采样读取比例实现音调变化，不修改原始播放时长。
// ========================================================================
class PitchEffect : public AudioEffect {
public:
    /**
     * @brief 构造变调效果器
     * @param semitones 变调半音数，正数升调、负数降调、0为原音，默认 0
     */
    PitchEffect(float semitones = 0.0f);

    /**
     * @brief 设置变调半音数值
     * @param semitones 目标变调量，单位半音
     */
    void set_semitones(float semitones);

    /**
     * @brief 对音频数据执行变调处理
     * @param buffer 浮点型音频数据缓冲区
     * @param frames 待处理音频帧数
     * @param channels 音频声道数
     * @param sample_rate 音频采样率
     */
    void process(float* buffer, int frames, int channels, int sample_rate) override;

    /**
     * @brief 重置变调读取位置与临时缓冲区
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
    float semitones_ = 0.0f;       // 变调半音数
    bool enabled_ = true;          // 音效启用标记
    std::vector<float> temp_buffer_; // 变调临时数据缓冲区
    float read_pos_ = 0.0f;        // 采样读取位置
    float ratio_ = 1.0f;           // 重采样比例系数
};
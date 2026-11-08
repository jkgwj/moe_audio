/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "engine/audio_effect.h"

// ========================================================================
// HighpassEffect — 一阶 IIR 高通滤波器
//
// 滤除低于截止频率的低频信号，保留高频音频内容。
// 内部自动根据采样率与截止频率计算滤波系数，支持动态修改参数。
// ========================================================================
class HighpassEffect : public AudioEffect {
public:
    /**
     * @brief 构造高通滤波器
     * @param cutoff_freq 滤波截止频率，单位赫兹，默认 500Hz
     */
    HighpassEffect(float cutoff_freq = 500.0f);

    /**
     * @brief 设置滤波器截止频率
     * @param cutoff_freq 新的截止频率，单位赫兹
     */
    void set_cutoff(float cutoff_freq);

    /**
     * @brief 对音频数据执行高通滤波处理
     * @param buffer 浮点型音频数据缓冲区
     * @param frames 待处理音频帧数
     * @param channels 音频声道数
     * @param sample_rate 音频采样率
     */
    void process(float* buffer, int frames, int channels, int sample_rate) override;

    /**
     * @brief 重置滤波历史状态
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
    /**
     * @brief 根据当前参数重新计算滤波系数
     */
    void update_coefficient();

    float cutoff_freq_ = 500.0f;   // 滤波截止频率(Hz)
    bool enabled_ = true;          // 音效启用标记
    float prev_in_ = 0.0f;         // 左声道上一帧输入采样
    float prev_out_ = 0.0f;        // 左声道上一帧输出采样
    float prev_in_r_ = 0.0f;       // 右声道上一帧输入采样
    float prev_out_r_ = 0.0f;      // 右声道上一帧输出采样
    float alpha_ = 0.0f;           // 滤波计算系数
    int sample_rate_ = 0;          // 当前音频采样率
};
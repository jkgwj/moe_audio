/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "engine/audio_effect.h"
#include <vector>

// ========================================================================
// ReverbEffect — 混响效果 (Schroeder 经典结构)
//
// 由 4 组梳状滤波器 + 2 组全通滤波器组合实现室内混响。
// 可调节房间大小、高频衰减、干湿信号比例，模拟不同空间声学效果。
// ========================================================================
class ReverbEffect : public AudioEffect {
public:
    /**
     * @brief 构造混响效果器
     * @param room_size 模拟房间大小，取值 0.0 ~ 1.0，越大回声延迟越长，默认 0.5
     * @param damping 高频衰减系数，取值 0.0 ~ 1.0，默认 0.5
     * @param wet 湿信号(混响)音量，取值 0.0 ~ 1.0，默认 0.3
     * @param dry 干信号(原声)音量，取值 0.0 ~ 1.0，默认 0.7
     */
    ReverbEffect(float room_size = 0.5f, float damping = 0.5f,
        float wet = 0.3f, float dry = 0.7f);

    /**
     * @brief 设置模拟房间大小
     * @param size 房间系数，取值 0.0 ~ 1.0
     */
    void set_room_size(float size);

    /**
     * @brief 设置高频衰减系数
     * @param damping 衰减系数，取值 0.0 ~ 1.0
     */
    void set_damping(float damping);

    /**
     * @brief 设置湿信号(混响)音量
     * @param wet 湿信号音量系数，取值 0.0 ~ 1.0
     */
    void set_wet(float wet);

    /**
     * @brief 设置干信号(原声)音量
     * @param dry 干信号音量系数，取值 0.0 ~ 1.0
     */
    void set_dry(float dry);

    /**
     * @brief 对音频数据执行混响处理
     * @param buffer 浮点型音频数据缓冲区
     * @param frames 待处理音频帧数
     * @param channels 音频声道数
     * @param sample_rate 音频采样率
     */
    void process(float* buffer, int frames, int channels, int sample_rate) override;

    /**
     * @brief 重置所有滤波器状态与缓冲区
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
     * @brief 根据当前参数更新所有滤波器配置
     */
    void update_params();

    float room_size_ = 0.5f;       // 模拟房间大小系数
    float damping_ = 0.5f;         // 高频衰减系数
    float wet_ = 0.3f;             // 湿信号(混响)音量系数
    float dry_ = 0.7f;             // 干信号(原声)音量系数
    bool enabled_ = true;          // 音效启用标记


    // CombFilter — 梳状滤波器 (混响基础单元)
    struct CombFilter {
        std::vector<float> buffer; // 延迟数据缓冲区
        int bufsize = 0;           // 缓冲区总长度
        int idx = 0;               // 缓冲区读写索引
        float feedback = 0.0f;     // 反馈系数
        float damp1 = 0.0f;        // 衰减系数A
        float damp2 = 0.0f;        // 衰减系数B
        float last = 0.0f;         // 上一帧输出采样
    };

    CombFilter combs_[4];          // 4组梳状滤波器

    // AllPassFilter — 全通滤波器 (混响基础单元)
    struct AllPassFilter {
        std::vector<float> buffer; // 延迟数据缓冲区
        int bufsize = 0;           // 缓冲区总长度
        int idx = 0;               // 缓冲区读写索引
    };

    AllPassFilter allpasses_[2];   // 2组全通滤波器
    int sample_rate_ = 0;          // 当前音频采样率
};
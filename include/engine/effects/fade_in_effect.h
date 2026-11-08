/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "engine/audio_effect.h"

// ========================================================================
// FadeInEffect — 音频淡入效果
//
// 实现音量从起始值线性提升至目标值的缓入过渡，支持自定义时长、起止音量。
// 可查询淡入是否完成，常用于音频开始播放的过渡场景。
// ========================================================================
class FadeInEffect : public AudioEffect {
public:
    /**
     * @brief 构造淡入效果器
     * @param duration_ms 淡入总时长，单位毫秒，默认 500ms
     * @param start_volume 起始音量，默认 0.0
     * @param target_volume 目标音量，默认 1.0
     */
    FadeInEffect(int duration_ms = 500, float start_volume = 0.0f,
        float target_volume = 1.0f);

    /**
     * @brief 设置淡入总时长
     * @param duration_ms 新的过渡时长，单位毫秒
     */
    void set_duration(int duration_ms);

    /**
     * @brief 设置淡入起止音量范围
     * @param start_vol 起始音量
     * @param target_vol 目标音量
     */
    void set_volume_range(float start_vol, float target_vol);

    /**
     * @brief 对音频数据执行淡入处理
     * @param buffer 浮点型音频数据缓冲区
     * @param frames 待处理音频帧数
     * @param channels 音频声道数
     * @param sample_rate 音频采样率
     */
    void process(float* buffer, int frames, int channels, int sample_rate) override;

    /**
     * @brief 重置淡入进度与状态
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

    /**
     * @brief 查询淡入过渡是否已完成
     * @return 淡入结束返回 true，仍在过渡中返回 false
     */
    bool is_done() const { return done_; }

    /** 一次性效果：有限时长、会自动完成，seek 时应被取消移除 */
    bool is_transient() const override { return true; }

private:
    int duration_ms_ = 500;        // 淡入总时长(毫秒)
    float start_volume_ = 0.0f;   // 淡入起始音量
    float target_volume_ = 1.0f;   // 淡入目标音量
    bool enabled_ = true;          // 音效启用标记
    bool done_ = false;            // 淡入完成标记
    uint64_t elapsed_frames_ = 0;  // 已处理帧数
    uint64_t total_frames_ = 0;    // 淡入所需总帧数
};
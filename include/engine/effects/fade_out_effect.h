/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "engine/audio_effect.h"
#include <functional>

// ========================================================================
// FadeOutEffect — 音频淡出效果
//
// 实现音量从起始值线性降低至目标值的缓出过渡，支持自定义时长、起止音量。
// 淡出完成后可触发外部回调，常用于音频停止、切歌等场景。
// ========================================================================
class FadeOutEffect : public AudioEffect {
public:
    /**
     * @brief 淡出完成回调函数类型
     */
    using DoneCallback = std::function<void()>;

    /**
     * @brief 构造淡出效果器
     * @param duration_ms 淡出总时长，单位毫秒，默认 500ms
     * @param start_volume 起始音量，默认 1.0
     * @param target_volume 目标音量，默认 0.0
     */
    FadeOutEffect(int duration_ms = 500, float start_volume = 1.0f,
        float target_volume = 0.0f);

    /**
     * @brief 设置淡出总时长
     * @param duration_ms 新的过渡时长，单位毫秒
     */
    void set_duration(int duration_ms);

    /**
     * @brief 设置淡出起止音量范围
     * @param start_vol 起始音量
     * @param target_vol 目标音量
     */
    void set_volume_range(float start_vol, float target_vol);

    /**
     * @brief 绑定淡出完成回调函数
     * @param cb 回调函数实例
     */
    void set_done_callback(DoneCallback cb) { on_done_ = std::move(cb); }

    /**
     * @brief 对音频数据执行淡出处理
     * @param buffer 浮点型音频数据缓冲区
     * @param frames 待处理音频帧数
     * @param channels 音频声道数
     * @param sample_rate 音频采样率
     */
    void process(float* buffer, int frames, int channels, int sample_rate) override;

    /**
     * @brief 重置淡出进度与状态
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
     * @brief 查询淡出过渡是否已完成
     * @return 淡出结束返回 true，仍在过渡中返回 false
     */
    bool is_done() const { return done_; }

    /** 一次性效果：有限时长、会自动完成，seek 时应被取消移除 */
    bool is_transient() const override { return true; }

private:
    int duration_ms_ = 500;        // 淡出总时长(毫秒)
    float start_volume_ = 1.0f;    // 淡出起始音量
    float target_volume_ = 0.0f;   // 淡出目标音量
    bool enabled_ = true;          // 音效启用标记
    bool done_ = false;            // 淡出完成标记
    bool callback_fired_ = false;  // 回调已触发标记
    uint64_t elapsed_frames_ = 0;  // 已处理帧数
    uint64_t total_frames_ = 0;    // 淡出所需总帧数
    DoneCallback on_done_;         // 淡出完成回调函数
};
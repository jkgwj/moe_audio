/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include <cstdint>

// ========================================================================
// AudioEffect — 音频效果抽象基类
//
// 所有音频特效（回声、混响、滤波、淡入淡出、变调等）的统一父类。
// 核心处理接口 process 会原地修改浮点音频缓冲区；
// 配套提供状态重置、启用开关、执行完成判断等通用接口。
// 音效禁用时音频数据直接透传，不做任何处理。
// ========================================================================
class AudioEffect {
public:
    /**
     * @brief 虚析构函数，保证派生类资源正常释放
     */
    virtual ~AudioEffect() = default;

    /**
     * @brief 音频数据处理核心接口，原地修改缓冲区内容
     * @param buffer 浮点型交织音频缓冲区，采样值范围 [-1.0, 1.0]
     * @param frames 待处理音频帧数
     * @param channels 音频声道数量
     * @param sample_rate 音频采样率
     */
    virtual void process(float* buffer, int frames, int channels,
        int sample_rate) = 0;

    /**
     * @brief 重置音效内部状态
     * 音频停止播放、重新开始播放时由引擎主动调用
     */
    virtual void reset() = 0;

    /**
     * @brief 判断当前音效是否执行完成
     * 如淡入、淡出类过渡音效结束后返回 true，引擎可安全移除该音效
     * @return 音效已完成返回 true，持续生效中返回 false
     */
    virtual bool is_done() const { return false; }

    /**
     * @brief 判断是否为一次性效果（有限时长、会自动完成）
     * 淡入、淡出等过渡效果返回 true——seek 时应被取消移除；
     * 混响、回声、滤波等持续效果返回 false——seek 时保留不动。
     * @return 一次性效果返回 true，持续效果返回 false
     */
    virtual bool is_transient() const { return false; }

    /**
     * @brief 开启或关闭音效
     * @param enabled true 启用音效，false 禁用（音频直接透传）
     */
    virtual void set_enabled(bool enabled) = 0;

    /**
     * @brief 查询音效当前启用状态
     * @return 已启用返回 true，已禁用返回 false
     */
    virtual bool is_enabled() const = 0;
};
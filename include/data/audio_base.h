/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "core/audio_types.h"

// ========================================================================
// AudioBase — 音频数据抽象基类
//
// 作为所有音频数据源的统一父类，内存PCM、磁盘流、网络流、程序化生成
// 等音频类型均继承此类。定义音频读取、信息查询、资源释放等通用接口，
// 同时提供帧数与毫秒相互换算、单帧字节计算等通用工具方法。
// ========================================================================
class AudioBase {
public:
    /**
     * @brief 虚析构函数，保证派生类资源正常释放
     */
    virtual ~AudioBase() = default;

    /**
     * @brief 获取音频格式配置信息
     * @return SDL 音频规格结构体，包含采样率、声道、采样格式
     */
    virtual SDL_AudioSpec get_audio_spec() const = 0;

    /**
     * @brief 获取音频总帧数
     * 流式音频无固定长度时，可返回 0 或 UINT64_MAX 表示长度未知
     * @return 音频总帧数
     */
    virtual uint64_t get_total_frames() const = 0;

    /**
     * @brief 读取指定范围的音频帧数据
     * @param buffer 调用方分配的输出数据缓冲区
     * @param frame_count 期望读取的音频帧数
     * @param start_frame 读取起始帧偏移，流式音频可忽略该参数
     * @return 实际成功读取的音频帧数
     */
    virtual uint64_t read_frames(void* buffer, uint64_t frame_count,
        uint64_t start_frame = 0) = 0;

    /**
     * @brief 校验当前音频实例是否有效可用
     * @return 实例正常可用返回 true，否则返回 false
     */
    virtual bool is_valid() const = 0;

    /**
     * @brief 获取音频总播放时长
     * @return 音频时长，单位毫秒
     */
    virtual int get_duration_ms() const = 0;

    /**
     * @brief 将音频读取位置重置到起始处，循环播放场景下调用
     * 流式音频需重写该接口，内存PCM音频默认无需额外操作
     */
    virtual void restart() {}

    /**
     * @brief 释放音频占用的各类资源
     */
    virtual void free() = 0;

    /**
     * @brief 计算单帧音频占用的字节数
     * @return 单帧数据字节大小
     */
    int get_bytes_per_frame() const {
        SDL_AudioSpec spec = get_audio_spec();
        return (SDL_AUDIO_BITSIZE(spec.format) / 8) * spec.channels;
    }

    /**
     * @brief 将毫秒时间转换为对应音频帧数
     * @param time_ms 时间值，单位毫秒
     * @return 换算后的音频帧数
     */
    uint64_t ms_to_frames(int time_ms) const {
        SDL_AudioSpec spec = get_audio_spec();
        if (spec.freq == 0) return 0;
        return static_cast<uint64_t>(static_cast<int64_t>(time_ms) * spec.freq / 1000);
    }

    /**
     * @brief 将音频帧数转换为对应毫秒时长
     * @param frames 音频帧数
     * @return 换算后的时间，单位毫秒
     */
    int frames_to_ms(uint64_t frames) const {
        SDL_AudioSpec spec = get_audio_spec();
        if (spec.freq == 0) return 0;
        return static_cast<int>(frames * 1000 / spec.freq);
    }

    MOE_AudioInfo info;  // 音频元信息，用于状态同步、回调等场景
};
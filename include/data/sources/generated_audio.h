/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "data/stream_audio_data.h"
#include <functional>

// ========================================================================
// GeneratedAudio — 程序化生成流式音频
//
// 通过回调函数实时动态合成音频数据，适用于合成器、噪声、测试音源等场景。
// 音频数据采用浮点型交织格式，采样值标准范围为 [-1.0, 1.0]。
// 支持指定总帧数（有限音频）或设置为 0 实现无限循环生成。
// ========================================================================
class GeneratedAudio : public StreamAudioData {
public:
    /**
     * @brief 音频生成回调函数类型
     * @param buffer 音频数据缓冲区，float 交织格式
     * @param frames 需要生成的音频帧数
     * @param channels 音频声道数
     * @param sample_rate 采样率
     */
    using GeneratorFunc = std::function<void(
        float* buffer, int frames, int channels, int sample_rate)>;

    /**
     * @brief 构造程序化音频生成器
     */
    GeneratedAudio();

    /**
     * @brief 析构音频生成器，释放相关资源
     */
    ~GeneratedAudio() override;

    /**
     * @brief 初始化音频生成参数与回调函数
     * @param spec 音频输出格式配置，固定为浮点采样格式
     * @param generator 音频数据生成回调函数
     * @param total_frames 音频总帧数，传 0 表示无限生成
     * @return 初始化成功返回 true，失败返回 false
     */
    bool setup(const SDL_AudioSpec& spec, GeneratorFunc generator,
        uint64_t total_frames = 0);

    /**
     * @brief 获取正弦波预设生成器
     * @param frequency 声波频率，默认 440Hz
     * @param amplitude 音量振幅，默认 0.5
     * @return 音频生成回调实例
     */
    static GeneratorFunc sine_wave(float frequency = 440.0f, float amplitude = 0.5f);

    /**
     * @brief 获取方波预设生成器
     * @param frequency 声波频率，默认 440Hz
     * @param amplitude 音量振幅，默认 0.3
     * @return 音频生成回调实例
     */
    static GeneratorFunc square_wave(float frequency = 440.0f, float amplitude = 0.3f);

    /**
     * @brief 获取白噪声预设生成器
     * @param amplitude 音量振幅，默认 0.3
     * @return 音频生成回调实例
     */
    static GeneratorFunc white_noise(float amplitude = 0.3f);

    /**
     * @brief 获取线性扫频预设生成器
     * @param freq_start 起始频率
     * @param freq_end 结束频率
     * @param sweep_duration_ms 扫频总时长(毫秒)
     * @param amplitude 音量振幅，默认 0.5
     * @return 音频生成回调实例
     */
    static GeneratorFunc sweep(float freq_start, float freq_end,
        int sweep_duration_ms, float amplitude = 0.5f);

    /**
     * @brief 克隆当前音频生成实例，创建独立的音频流
     * @return 新的流式音频对象独占指针
     */
    std::unique_ptr<StreamAudioData> clone() const override;

    /**
     * @brief 启动音频生成流程
     * @param target_rate 忽略（程序化生成按 setup 时指定的 spec.freq 原生生成）
     * @return 启动结果，基类接口统一实现
     */
    bool open(int target_rate = 0) override;

    /**
     * @brief 停止音频生成，重置运行状态
     */
    void close() override;

    /**
     * @brief 判断音频流是否到达末尾
     * 无限生成模式永远返回 false
     * @return 有限帧模式播放完毕返回 true，否则返回 false
     */
    bool is_eof() const override;

    /**
     * @brief 跳转到指定音频帧位置
     * @param frame 目标帧索引
     * @return 实际跳转的帧编号，跳转失败返回负数
     */
    int64_t seek_frame(uint64_t frame) override;

    /**
     * @brief 获取当前音频输出格式配置
     * @return SDL 音频规格结构体
     */
    SDL_AudioSpec get_audio_spec() const override;

    /**
     * @brief 获取音频总帧数
     * @return 总帧数，0 代表无限生成
     */
    uint64_t get_total_frames() const override;

    /**
     * @brief 读取/生成指定数量音频帧数据
     * @param buffer 接收音频数据的目标缓冲区
     * @param frame_count 需要生成/读取的帧数量
     * @param start_frame 读取起始帧位置
     * @return 实际生成/读取的帧数量
     */
    uint64_t read_frames(void* buffer, uint64_t frame_count,
        uint64_t start_frame = 0) override;

    /**
     * @brief 校验音频生成器配置是否有效
     * @return 配置正常可用返回 true，否则返回 false
     */
    bool is_valid() const override;

    /**
     * @brief 获取音频总播放时长，单位毫秒
     * 无限生成模式返回 0
     * @return 音频时长(ms)
     */
    int get_duration_ms() const override;

    /**
     * @brief 释放音频相关资源与回调句柄
     */
    void free() override;

private:
    SDL_AudioSpec       audio_spec_{};     ///< 音频输出格式配置
    GeneratorFunc       generator_;        ///< 音频数据生成回调函数
    uint64_t            total_frames_ = 0; ///< 音频总帧数，0 表示无限模式
    bool                is_valid_ = false; ///< 实例有效性标记
    bool                started_ = false;   ///< 音频生成启动状态标记
};
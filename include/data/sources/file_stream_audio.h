/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "data/stream_audio_data.h"
#include "miniaudio.h"
#include <string>
#include <memory>

// ========================================================================
// FileStreamAudio — 磁盘文件流式音频解码器
//
// 基于 miniaudio 实现文件流式解码与播放，原生支持 WAV/FLAC/MP3/Vorbis
// 等主流音频格式。无加密处理，直接读取原始音频文件（封包资源请使用
// PackagedStreamAudioData）。
// 每次调用 Play 会通过 clone() 生成独立解码实例，互不干扰。
// ========================================================================
class FileStreamAudio : public StreamAudioData {
public:
    /**
     * @brief 构造磁盘文件流式音频对象
     * @param file_path 音频文件完整路径
     */
    explicit FileStreamAudio(const std::string& file_path);

    /**
     * @brief 析构音频对象，关闭解码器并释放资源
     */
    ~FileStreamAudio() override;

    /**
     * @brief 打开音频文件并初始化解码器
     * @param target_rate 目标输出采样率(Hz)，0 = 按源率输出（不重采样）
     * @return 打开成功返回 true，失败返回 false
     */
    bool open(int target_rate = 0) override;

    /**
     * @brief 关闭解码器，释放文件与解码资源
     */
    void close() override;

    /**
     * @brief 判断音频流是否读取到末尾
     * @return 已到文件末尾返回 true，否则返回 false
     */
    bool is_eof() const override;

    /**
     * @brief 定位到指定音频帧位置
     * @param frame 目标帧索引
     * @return 实际跳转至的帧编号，负数代表跳转失败
     */
    int64_t seek_frame(uint64_t frame) override;

    /**
     * @brief 克隆当前音频实例，生成独立的解码流
     * @return 新的流式音频对象独占指针
     */
    std::unique_ptr<StreamAudioData> clone() const override;

    /**
     * @brief 获取音频输出格式配置信息
     * @return SDL 音频规格结构体
     */
    SDL_AudioSpec get_audio_spec() const override;

    /**
     * @brief 获取音频总帧数
     * @return 完整 PCM 音频帧总数
     */
    uint64_t get_total_frames() const override;

    /**
     * @brief 读取指定数量音频帧到缓冲区
     * @param buffer 接收音频数据的目标缓冲区
     * @param frame_count 需要读取的帧数量
     * @param start_frame 读取起始帧位置，默认从当前位置读取
     * @return 实际成功读取的帧数量
     */
    uint64_t read_frames(void* buffer, uint64_t frame_count,
        uint64_t start_frame = 0) override;

    /**
     * @brief 校验当前音频实例与解码器是否有效
     * @return 有效可用返回 true，无效返回 false
     */
    bool is_valid() const override;

    /**
     * @brief 获取音频总时长，单位毫秒
     * @return 音频播放时长(ms)
     */
    int get_duration_ms() const override;

    /**
     * @brief 释放音频相关资源
     */
    void free() override;

private:
    /**
     * @brief 将 miniaudio 音频格式转换为 SDL 音频格式枚举
     * @param fmt miniaudio 原始格式标识
     * @return 对应 SDL 音频格式
     */
    static SDL_AudioFormat _to_sdl_format(ma_format fmt);

    std::string         file_path_;                   ///< 音频文件路径
    ma_decoder          decoder_{};                   ///< miniaudio 解码器实例
    bool                decoder_initialized_ = false; ///< 解码器初始化标记
    bool                eof_ = false;                 ///< 音频流结束标记

    SDL_AudioSpec       output_spec_{};               ///< 音频输出规格配置
    uint64_t            total_pcm_frames_ = 0;        ///< 音频总 PCM 帧数
};
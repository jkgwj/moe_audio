/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "data/audio_base.h"
#include <vector>
#include <memory>
#include <string>

// ========================================================================
// PCMAudioData — 内存驻留 PCM 音频数据
//
// 将整段音频完整加载至内存中存储，支持多通道、多读取者共享访问。
// 可通过 start_frame 参数指定读取起始位置，支持随机帧寻址。
// 提供普通构造与接管外部内存的工厂接口，灵活管理内存所有权。
// ========================================================================
class PCMAudioData : public AudioBase {
public:
    /**
     * @brief 默认构造函数，创建空音频数据对象
     */
    PCMAudioData() = default;

    /**
     * @brief 从外部内存数据构造PCM音频对象
     * @param data PCM原始音频数据指针
     * @param data_size 数据总字节大小
     * @param spec 音频格式规格配置
     */
    PCMAudioData(const void* data, uint64_t data_size, const SDL_AudioSpec& spec);

    /**
     * @brief 从已有内存数据创建实例，直接接管内存所有权（不拷贝数据）
     * @param data 待接管的PCM数据指针
     * @param data_size 数据总字节大小
     * @param spec 音频格式规格配置
     * @return PCM音频对象独占智能指针
     */
    static std::unique_ptr<PCMAudioData> create_from_existing(
        void* data, uint64_t data_size, const SDL_AudioSpec& spec);

    /**
     * @brief 获取当前音频的格式配置
     * @return SDL 音频规格结构体
     */
    SDL_AudioSpec get_audio_spec() const override;

    /**
     * @brief 获取音频总帧数
     * @return 完整PCM音频帧总数
     */
    uint64_t get_total_frames() const override;

    /**
     * @brief 从指定起始帧读取音频数据到缓冲区
     * @param buffer 接收音频数据的目标缓冲区
     * @param frame_count 需要读取的帧数量
     * @param start_frame 读取起始帧索引
     * @return 实际成功读取的帧数量
     */
    uint64_t read_frames(void* buffer, uint64_t frame_count,
        uint64_t start_frame = 0) override;

    /**
     * @brief 校验音频数据实例是否有效
     * @return 数据正常可用返回 true，否则返回 false
     */
    bool is_valid() const override;

    /**
     * @brief 获取音频总播放时长，单位毫秒
     * @return 音频时长(ms)
     */
    int get_duration_ms() const override;

    /**
     * @brief 释放音频占用的内存资源
     */
    void free() override;

    /**
     * @brief 获取原始PCM数据容器只读引用
     * @return 字节数组常量引用
     */
    const std::vector<uint8_t>& get_raw_data() const { return audio_data_; }

    /**
     * @brief 获取音频数据总字节大小
     * @return 数据字节数
     */
    size_t get_data_size() const { return audio_data_.size(); }

private:
    std::vector<uint8_t> audio_data_;   ///< PCM 原始音频数据缓冲区
    SDL_AudioSpec audio_spec_{};        ///< 音频格式规格配置
    uint64_t total_frames_ = 0;         ///< 音频总帧数
    bool is_valid_ = false;             ///< 音频数据有效性标记
};
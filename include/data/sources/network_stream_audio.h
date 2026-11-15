/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "data/stream_audio_data.h"
#include <vector>
#include <functional>
#include <mutex>

// ========================================================================
// NetworkStreamAudio — 网络音频流
//
// 实现网络音频边接收、边播放逻辑，内部采用环形缓冲区解耦网络接收线程
// 与读取线程（填充线程）。网络数据由外部模块负责传输，通过 push_data 接口写入缓冲。
// 支持缓冲区欠载回调、流结束标记，具备多线程安全写入能力。
// ========================================================================
class NetworkStreamAudio : public StreamAudioData {
public:
    /**
     * @brief 构造网络音频流对象
     */
    NetworkStreamAudio();

    /**
     * @brief 析构对象，释放缓冲区与相关资源
     */
    ~NetworkStreamAudio() override;

    /**
     * @brief 初始化音频流并配置格式参数
     * @param spec 网络侧原始音频格式
     * @param output_spec 音频引擎最终输出格式
     * @return 初始化成功返回 true，失败返回 false
     */
    bool init(const SDL_AudioSpec& spec, const SDL_AudioSpec& output_spec);

    /**
     * @brief 向环形缓冲区推入网络接收的音频数据
     * 支持任意线程调用，内部通过互斥锁保证线程安全
     * @param data 待写入的音频数据指针
     * @param size 数据字节大小
     * @return 实际成功写入缓冲区的字节数
     */
    uint64_t push_data(const void* data, uint64_t size);

    /**
     * @brief 标记网络音频流正式结束
     * 通常在服务端关闭网络连接时调用
     */
    void mark_eof();

    /**
     * @brief 缓冲区欠载回调函数类型
     * 缓冲区无数据且未标记流结束时触发
     */
    using UnderrunCallback = std::function<void()>;

    /**
     * @brief 设置缓冲区欠载回调函数
     * @param cb 欠载触发时执行的回调实例
     */
    void set_underrun_callback(UnderrunCallback cb);

    /**
     * @brief 克隆当前网络音频流实例
     * @return 新的流式音频对象独占指针
     */
    std::unique_ptr<StreamAudioData> clone() const override;

    /**
     * @brief 启动音频流播放状态
     * @param target_rate 忽略（网络流按 init 时的原生格式，不重采样）
     * @return 启动结果
     */
    bool open(int target_rate = 0) override;

    /**
     * @brief 停止音频流，重置读取状态
     */
    void close() override;

    /**
     * @brief 判断音频流是否已全部读取完毕
     * @return 流结束且缓冲数据耗尽返回 true，否则返回 false
     */
    bool is_eof() const override;

    /**
     * @brief 音频流不支持帧跳转定位
     * @param frame 目标帧索引
     * @return 固定返回负数，表示跳转不支持
     */
    int64_t seek_frame(uint64_t frame) override;

    /**
     * @brief 获取音频输出格式配置信息
     * @return SDL 音频规格结构体
     */
    SDL_AudioSpec get_audio_spec() const override;

    /**
     * @brief 网络流无固定总帧数
     * @return 固定返回 0
     */
    uint64_t get_total_frames() const override;

    /**
     * @brief 从环形缓冲区读取指定数量音频帧
     * @param buffer 接收音频数据的目标缓冲区
     * @param frame_count 需要读取的帧数量
     * @param start_frame 读取起始帧位置，网络流忽略该参数
     * @return 实际成功读取的帧数量
     */
    uint64_t read_frames(void* buffer, uint64_t frame_count,
        uint64_t start_frame = 0) override;

    /**
     * @brief 校验当前音频流实例是否初始化有效
     * @return 实例可用返回 true，否则返回 false
     */
    bool is_valid() const override;

    /**
     * @brief 网络流无固定总时长
     * @return 固定返回 0
     */
    int get_duration_ms() const override;

    /**
     * @brief 清空缓冲区、重置状态并释放资源
     */
    void free() override;

private:
    SDL_AudioSpec        audio_spec_{};         ///< 网络原始音频格式
    SDL_AudioSpec        output_spec_{};        ///< 引擎输出音频格式

    std::vector<uint8_t> ring_buffer_;          ///< 环形数据缓冲区
    uint64_t             ring_capacity_ = 0;    ///< 环形缓冲区总容量（字节）
    uint64_t             ring_write_pos_ = 0;   ///< 网络线程写入位置
    uint64_t             ring_read_pos_ = 0;    ///< 读取线程的读取位置
    std::mutex           buffer_mutex_;         ///< 缓冲区读写互斥锁

    bool                 eof_signaled_ = false; ///< 外部标记的流结束标志
    bool                 eof_consumed_ = false; ///< 缓冲区数据是否已全部读完
    bool                 is_valid_ = false;     ///< 实例有效性标记

    UnderrunCallback     underrun_callback_;    ///< 缓冲区欠载回调函数
};
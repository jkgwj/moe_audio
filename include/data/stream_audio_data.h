/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "data/stream_cursor.h"
#include <atomic>
#include <memory>

// ========================================================================
// StreamAudioData — 流式音频数据抽象基类
//
// 数据不会一次性全量载入内存，按需从外部数据源逐块读取。
// 支持磁盘文件、网络流、实时生成音频等场景；每次播放通过 clone()
// 创建独立实例，每个实例拥有独立的读写位置与状态。
// 接口约定：read_frames 会忽略 start_frame 参数，始终从当前流位置顺序读取。
// ========================================================================
class StreamAudioData : public IStreamCursor {
public:
    /**
     * @brief 虚析构函数，保证派生类资源正常释放
     */
    ~StreamAudioData() override = default;

    /**
     * @brief 打开音频数据源，初始化流状态
     * @param target_rate 目标输出采样率(Hz)，0 = 按源率输出（不重采样）
     *        非 0 时解码器内部重采样到该率（如设备率），帧口径统一为输出率
     * @return 打开成功返回 true，失败返回 false
     */
    virtual bool open(int target_rate = 0) = 0;

    /**
     * @brief 关闭音频数据源，重置流状态
     */
    virtual void close() = 0;

    /**
     * @brief 判断音频流是否已经读取到末尾
     * @return 到达流末尾返回 true，否则返回 false
     */
    virtual bool is_eof() const = 0;

    /**
     * @brief 将音频流跳转到指定帧位置
     * @param frame 目标帧索引
     * @return 实际跳转至的帧编号，跳转失败返回 -1
     */
    virtual int64_t seek_frame(uint64_t frame) = 0;

    /**
     * @brief 顺序读取音频帧，流式模式下忽略 start_frame 参数
     * @param buffer 接收音频数据的目标缓冲区
     * @param frame_count 需要读取的帧数量
     * @param start_frame 起始帧位置，流式流该参数无效
     * @return 实际成功读取的帧数量
     */
    uint64_t read_frames(void* buffer, uint64_t frame_count,
        uint64_t start_frame = 0) override = 0;

    // ======== IStreamCursor 的三个接口：委托顺序读 / seek / 位置 ========
    /** @brief 顺序读取帧，转发到 read_frames（流式源忽略起始帧参数） */
    uint64_t read_next(void* buffer, uint64_t frame_count) override {
        return read_frames(buffer, frame_count, 0);  // 流式忽略 start_frame，等价顺序读
    }
    /** @brief 跳转游标，转发到 seek_frame；返回是否成功 */
    bool seek(uint64_t frame) override {
        return seek_frame(frame) == 0;
    }
    /** @brief 当前读取帧位置 */
    uint64_t position() const override {
        return current_frame_.load();
    }

    /**
     * @brief 获取当前流的读取帧位置
     * @return 当前帧索引
     */
    uint64_t get_current_frame() const { return current_frame_.load(); }

    /**
     * @brief 重置音频流到起始位置，循环播放时由引擎主动调用
     */
    void restart() override { seek_frame(0); }

    /**
     * @brief 克隆当前音频流实例，生成拥有独立读写状态的新对象
     * @return 流式音频对象独占智能指针
     */
    virtual std::unique_ptr<StreamAudioData> clone() const = 0;

protected:
    std::atomic<uint64_t> current_frame_{ 0 };  ///< 当前读取帧位置（原子变量）
};
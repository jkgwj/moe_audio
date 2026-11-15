/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "data/audio_base.h"

// ========================================================================
// IStreamCursor — 流式数据源游标（阻塞读取，仅由填充线程调用）
//
// 继承 AudioBase 复用格式/时长/有效性查询，新增"顺序读 / 跳转 / 位置查询"
// 三个操作。游标持有数据源侧唯一的解码位置：
//   seek     = 移动游标（重定位解码器并清空内部缓存）；
//   prefetch = 填充线程（StreamPrefetchEngine）持有游标并大块调用 read_next，
//              通过 ma_pcm_rb 环形缓冲与音频线程解耦。
//
// 线程归属：
//   - 游标由唯一的消费者线程拥有，即填充线程。跨线程操作（seek/stop）
//     由引擎先把通道置 Paused 并解绑音频流（音频线程停止访问），
//     再通过 seek 请求序号通知填充线程执行。
//   - position() 仅由游标拥有者线程调用（非原子、非跨线程安全）；跨线程查询
//     播放位置请读 AudioChannel::read_position 原子快照。
//   - read_next() 可能阻塞（磁盘 I/O、解码、解密），禁止在【音频线程】调用；
//     音频线程只通过 IPlaybackSource 的非阻塞接口取数。
// ========================================================================
class IStreamCursor : public AudioBase {
public:
    /** @brief 虚析构函数，保证派生类的游标资源正常释放 */
    ~IStreamCursor() override = default;

    /**
     * @brief 顺序读取 frame_count 帧并推进游标
     * @param buffer 输出缓冲区
     * @param frame_count 期望读取帧数
     * @return 实际读取帧数（0 表示到达末尾或读取失败）
     * @note 【填充线程】调用，可能阻塞；禁止在【音频线程】调用。
     */
    virtual uint64_t read_next(void* buffer, uint64_t frame_count) = 0;

    /**
     * @brief 跳转游标到指定帧（冲掉解码器/重采样内部缓存）
     * @param frame 目标帧（越界时由实现截断到 [0, total]）
     * @return 跳转成功返回 true
     * @note 【填充线程】调用，可能阻塞。
     */
    virtual bool seek(uint64_t frame) = 0;

    /**
     * @brief 查询当前游标位置（帧）
     * @return 当前帧索引
     * @note 【填充线程】由游标拥有者线程调用，非跨线程安全。
     */
    virtual uint64_t position() const = 0;
};

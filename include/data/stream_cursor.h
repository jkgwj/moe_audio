/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "data/audio_base.h"

// ========================================================================
// IStreamCursor — 流式数据源游标（阻塞读，填充线程专用）
//
// 继承 AudioBase 复用格式/时长/有效性查询，新增"顺序读 / 跳转 / 位置查询"
// 三件套。游标拥有唯一权威"解码位置"（数据源侧）：
//   seek     = 移动游标（重定位解码器，冲内部缓存）；
//   prefetch = 填充线程（StreamPrefetchEngine）持有游标大块 read_next，
//              经 ma_pcm_rb 环形缓冲与音频线程解耦。
//
// 线程契约：
//   - 游标由"唯一消费者线程"拥有：prefetch 落地后是填充线程；跨线程操作
//     （seek/stop）由引擎经"静默协议 + 代际信号"切换拥有权后执行。
//   - position() 仅游标拥有者线程调用（非原子、非跨线程安全）；跨线程查
//     位置走 AudioChannel::read_position 原子快照。
//   - read_next() 可能阻塞（磁盘 I/O + 解码 + 解密），禁止在实时音频回调
//     线程直接调用——音频线程走 IPlaybackSource 非阻塞消费面（已由 prefetch 根治）。
// ========================================================================
class IStreamCursor : public AudioBase {
public:
    ~IStreamCursor() override = default;

    /**
     * @brief 顺序读取 frame_count 帧并推进游标
     * @param buffer 输出缓冲区
     * @param frame_count 期望读取帧数
     * @return 实际读取帧数（0 = 到达末尾或错误）
     * 【阻塞契约】可能阻塞，禁止在实时音频回调线程直接调用
     */
    virtual uint64_t read_next(void* buffer, uint64_t frame_count) = 0;

    /**
     * @brief 跳转游标到指定帧（冲掉解码器/重采样内部缓存）
     * @param frame 目标帧（越界由实现 clamp 到 [0, total]）
     * @return 跳转成功返回 true
     */
    virtual bool seek(uint64_t frame) = 0;

    /**
     * @brief 查询当前游标位置（帧）
     * @return 当前帧索引
     * 【线程归属】仅游标拥有者线程调用（音频线程 / 未来填充线程），非跨线程安全
     */
    virtual uint64_t position() const = 0;
};

/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "data/audio_base.h"

// ========================================================================
// IPlaybackSource — 非阻塞播放消费面（音频线程唯一入口）
//
// 继承 AudioBase 复用格式/时长/有效性查询，新增"非阻塞取帧 / 结束判定 /
// 跳转 / 位置"消费面。与 IStreamCursor（阻塞数据源）分离：
//   - IStreamCursor::read_next 恒阻塞（解码+解密+I/O），只被填充线程消费；
//   - IPlaybackSource::read_available 恒非阻塞，只被音频线程消费。
// 类型级保证：音频线程持 IPlaybackSource，永不触碰阻塞数据源。
//
// 循环语义（Design Y）：loop/EOF 归 source 自身（PcmPlaybackSource 内存直读
// 回绕、StreamPlaybackSource 填充线程回绕），音频线程是纯 drain，不再持有 loop。
// ========================================================================
class IPlaybackSource : public AudioBase {
public:
    ~IPlaybackSource() override = default;

    /**
     * @brief 非阻塞取 ≤n 帧（内部跨 loop 回绕，返回连续段）
     * @param buffer 输出缓冲（格式见 get_audio_spec，F32 交织）
     * @param n 期望帧数
     * @return 实际帧数；0 = 当前无数据（underrun 或 finished）
     * 【音频线程调用，非阻塞】
     */
    virtual uint64_t read_available(void* buffer, uint64_t n) = 0;

    /**
     * @brief 所有循环播完（最终 EOF）
     * 【音频线程调用】
     */
    virtual bool finished() const = 0;

    /**
     * @brief 跳转播放位置
     * @param frame 目标帧
     * @return true=落地；false=超时（异步源不回滚，代际仍挂）
     * 【命令线程调用，静默协议下】
     */
    virtual bool seek(uint64_t frame) = 0;

    /**
     * @brief 当前轮内播放位置（帧，0..total）
     * 【音频线程调用】
     */
    virtual uint64_t position() const = 0;

    /**
     * @brief 未处理的异步 seek 代际，0=无（同步源恒 0）
     * 【命令线程调用；tick 用它判"挂起的 seek 是否已落地"】
     */
    virtual uint64_t pending_generation() const { return 0; }

    /**
     * @brief 更新循环次数（loop 回绕判据读取）
     * 【命令线程调用】
     */
    virtual void set_loop_count(int n) = 0;
};

/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "data/audio_base.h"

// ========================================================================
// IPlaybackSource — 音频线程使用的非阻塞播放接口
//
// 继承 AudioBase 复用格式/时长/有效性查询，新增"非阻塞取帧 / 结束判定 /
// 跳转 / 位置"接口。与 IStreamCursor（阻塞数据源）分离：
//   - IStreamCursor::read_next 可能阻塞（解码、解密、I/O），只由填充线程调用；
//   - IPlaybackSource::read_available 不阻塞，只由音频线程调用。
// 接口分层保证：音频线程只持有 IPlaybackSource，不会触碰阻塞数据源。
//
// 循环语义：循环回绕与 EOF 由播放源自身维护（PcmPlaybackSource 在内存中回绕，
// StreamPlaybackSource 由填充线程回绕）；音频线程只从源取数，不维护循环计数。
// ========================================================================
class IPlaybackSource : public AudioBase {
public:
    /** @brief 虚析构函数，保证派生类的播放源资源正常释放 */
    ~IPlaybackSource() override = default;

    /**
     * @brief 非阻塞取 ≤n 帧（内部跨 loop 回绕，返回连续段）
     * @param buffer 输出缓冲（格式见 get_audio_spec，F32 交织）
     * @param n 期望帧数
     * @return 实际帧数；0 表示当前无数据（缓冲区欠载或已播完）
     * @note 【音频线程】调用，不阻塞。
     */
    virtual uint64_t read_available(void* buffer, uint64_t n) = 0;

    /**
     * @brief 所有循环是否已播完（到达最终 EOF）
     * @return 已播完返回 true
     * @note 【音频线程】调用。
     */
    virtual bool finished() const = 0;

    /**
     * @brief 跳转播放位置
     * @param frame 目标帧
     * @return true 表示已落地；false 表示超时（异步源不回滚，未完成的 seek
     *         仍处于挂起状态，可通过 pending_generation() 查询）
     * @note 【命令线程】调用。调用前通道已置 Paused 并解绑音频流，
     *       音频线程不再访问本对象。
     */
    virtual bool seek(uint64_t frame) = 0;

    /**
     * @brief 当前轮次内的播放位置（帧，范围 0..total）
     * @return 当前轮次内的帧位置
     * @note 【音频线程】调用。
     */
    virtual uint64_t position() const = 0;

    /**
     * @brief 未完成的异步 seek 请求序号，0 表示无挂起请求（同步源恒为 0）
     * @return 未完成的 seek 请求序号
     * @note 【命令线程】调用，用于判断挂起的 seek 是否已落地。
     */
    virtual uint64_t pending_generation() const { return 0; }

    /**
     * @brief 更新循环次数（供播放源判断回绕时机）
     * @param n 循环次数：-1 表示无限循环，N 表示播放 N 轮
     * @note 【命令线程】调用。
     */
    virtual void set_loop_count(int n) = 0;
};

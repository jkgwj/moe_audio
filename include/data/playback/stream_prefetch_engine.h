/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include <SDL3/SDL_audio.h>
#include "miniaudio.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>

class StreamAudioData;

// ========================================================================
// StreamPrefetchEngine — 流式预取引擎（纯流水线组件，不继承 AudioBase）
//
// 把一个已打开的流式游标（StreamAudioData，阻塞式 read_next）接到一个
// 单生产者单消费者（SPSC）的无锁环形缓冲区（ma_pcm_rb，F32 交织、
// 源声道数、设备采样率）上：
//   - 填充线程持有游标，大块调用 read_next 完成解码与解密，直接写入环形缓冲区；
//   - 音频线程通过 drain() 非阻塞取出，不触碰 I/O、解码或解密。
//
// 线程归属：
//   - drain/finished/position 由【音频线程】调用；
//   - seek/stop/set_loop_count/pending_generation 由【命令线程】调用；
//   - play_frame_ 有两个写者（音频线程在 drain 中推进、命令线程在 seek 时直接设置）；
//     两者不会并发：执行 seek 前，通道已置 Paused 并解绑音频流，音频线程已静止。
//     填充线程永不写播放位置。
//
// 位置语义：position() 返回当前轮次内的播放帧（0..total）；循环状态下按
// 总帧数取模回绕，单轮状态下线性推进到 total 后标记为已播完。
// ========================================================================
class StreamPrefetchEngine {
public:
    /**
     * @brief 构造引擎并启动填充线程
     * @param cursor 已 open 的流式游标（设备率、F32、total>0），引擎接管所有权
     * @param loop_count 循环次数（-1=无限，1=单轮，N=固定 N 轮）
     */
    StreamPrefetchEngine(std::unique_ptr<StreamAudioData> cursor, int loop_count);

    /**
     * @brief 停止填充线程并释放资源（join 阻塞至多一个 read_next 时长）
     */
    ~StreamPrefetchEngine();

    StreamPrefetchEngine(const StreamPrefetchEngine&) = delete;
    StreamPrefetchEngine& operator=(const StreamPrefetchEngine&) = delete;

    /**
     * @brief 非阻塞取出不超过 frame_count 帧（F32 交织）
     * @param buffer 输出缓冲区
     * @param frame_count 期望取出的帧数
     * @return 实际取出的帧数；0 表示当前无数据（缓冲区欠载或已播完）
     * @note 【音频线程】调用。
     */
    uint64_t drain(void* buffer, uint64_t frame_count);

    /**
     * @brief 所有循环是否已播完（到达最终 EOF）
     * @return 已播完返回 true
     * @note 【音频线程】调用。
     */
    bool finished() const { return finished_.load(std::memory_order_acquire); }

    /**
     * @brief 当前轮次内的播放位置（帧，范围 0..total）
     * @return 当前轮次内的帧位置
     * @note 【音频线程】调用。
     */
    uint64_t position() const { return play_frame_.load(std::memory_order_relaxed); }

    /**
     * @brief 跳转播放位置：同步设置位置、通知填充线程重定位，并等待其回执
     * @param frame 目标帧
     * @return true 表示已在 PREFETCH_SEEK_TIMEOUT_MS 内落地；false 表示超时
     *         （不回滚，未完成的 seek 仍处于挂起状态）
     * @note 【命令线程】调用。调用前通道已置 Paused 并解绑音频流，
     *       音频线程已静止。
     */
    bool seek(uint64_t frame);

    /**
     * @brief 停止填充线程并等待其退出
     * @note 【命令线程】调用。
     */
    void stop();

    /**
     * @brief 获取输出格式（构造期从游标读取一次）
     * @return 输出音频格式
     */
    SDL_AudioSpec spec() const { return spec_; }

    /**
     * @brief 获取总帧数（构造期从游标读取一次）
     * @return 总帧数
     */
    uint64_t total_frames() const { return total_frames_; }

    /**
     * @brief 更新循环次数（供填充线程判断回绕时机）
     * @param n 循环次数：-1 表示无限循环，N 表示播放 N 轮
     * @note 【命令线程】调用。
     */
    void set_loop_count(int n) { loop_count_.store(n, std::memory_order_relaxed); }

    /**
     * @brief 未完成的异步 seek 请求序号，0 表示无挂起请求
     * @return 未完成的 seek 请求序号
     * @note 【命令线程】调用，命令线程周期轮询时用它判断挂起的 seek 是否已落地。
     */
    uint64_t pending_generation() const;

    /**
     * @brief 获取缓冲区欠载计数（诊断观测）
     * @return 累计欠载次数
     */
    uint64_t underrun_count() const { return underrun_count_.load(std::memory_order_relaxed); }

private:
    void fill_loop();                              // 填充线程主循环
    void advance_play_frame(uint64_t n);           // drain 推进位置（% total 回绕）

    // ======== 构造期缓存（只读，无原子） ========
    SDL_AudioSpec spec_{};
    uint64_t total_frames_ = 0;
    int channels_ = 0;
    int bytes_per_frame_ = 0;
    int ring_frames_ = 0;
    int chunk_frames_ = 0;

    // ======== 数据源与环形缓冲区 ========
    std::unique_ptr<StreamAudioData> cursor_;      ///< 填充线程独占
    ma_pcm_rb ring_{};                             ///< F32 交织，单生产者单消费者无锁
    bool ring_initialized_ = false;                ///< 构造失败早退时避免对未初始化对象调用 uninit

    // ======== 控制原子（命令线程写、填充线程读） ========
    std::atomic<bool>     stop_requested_{ false };
    std::atomic<uint64_t> seek_target_{ 0 };
    std::atomic<uint64_t> seek_generation_{ 0 };   ///< seek 请求序号（release 发布）
    std::atomic<uint64_t> seek_processed_{ 0 };    ///< 已处理的 seek 请求序号（release 回执）
    std::atomic<int>      loop_count_{ 1 };

    // ======== 状态原子（填充线程写、音频线程读） ========
    std::atomic<bool>     finished_{ false };
    std::atomic<uint64_t> underrun_count_{ 0 };

    // ======== 播放位置（音频线程在 drain 中写、命令线程在 seek 时写，两者不并发） ========
    std::atomic<uint64_t> play_frame_{ 0 };

    std::thread fill_thread_;
};

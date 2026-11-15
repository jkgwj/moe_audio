/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "core/audio_types.h"
#include "core/audio_config.h"
#include "data/audio_base.h"
#include "engine/effect_chain.h"
#include "data/playback_source.h"
#include <SDL3/SDL_audio.h>
#include <atomic>
#include <queue>
#include <mutex>
#include <memory>

// ========================================================================
// AudioChannel — 音频播放通道
//
// 对应独立的声音播放槽位，引擎统一管理内部 SDL_AudioStream 生命周期。
// 数据源统一为 IPlaybackSource 播放源（非阻塞取帧 + 位置 + seek + 结束）：
// 1. 共享PCM：PcmPlaybackSource 包装 shared_ptr<PCMAudioData> + 帧索引，多通道共享资产；
// 2. 独占流式：StreamPlaybackSource 包装填充线程 + 环形缓冲，通道持有所有权。
// 集成播放状态、音量、循环、同步回调、单通道音效链、淡出标记等能力。
//
// 字段访问规则：
//   audio_key / source_ 两个数据字段的所有非音频线程读写都必须在 setup_mutex
//   下进行，由命令线程与同步通道接口的写者串行化。
//   音频线程禁止获取 setup_mutex；它只在 state==Playing 时读取 source_，
//   且数据字段先于状态字段写入，保证解引用时对象有效。get_source() 返回裸指针，
//   不增加引用计数，以满足音频线程不触碰引用计数的约束。
//   原子量字段（state/is_active/volume/read_position/循环/pending_seek_gen_）
//   不受 setup_mutex 约束。
//   read_position 是发布用的原子快照：音频线程每次回调写入 source->position()，
//   其他线程只读。
//   pending_seek_gen_ / seek_hold_deadline_ 是 seek 超时后的挂起状态
//   （命令线程写，命令线程周期轮询读）。
//   锁顺序（由外到内）：map_mutex_ → cache_mutex_ → setup_mutex → {queue_mutex, 设备锁}。
// ========================================================================
struct AudioChannel {
    AudioKey audio_key;                                 ///< 音频资源唯一标识

    // 播放源：统一非阻塞取帧 / seek / 位置语义，源持有唯一的播放位置与循环状态
    std::shared_ptr<IPlaybackSource> source_;

    // 数据字段（audio_key/source_）的写者串行化锁：
    // 由命令线程与同步通道接口的调用线程持有；音频线程永不获取
    std::mutex setup_mutex;

    SDL_AudioStream* stream = nullptr;                  ///< SDL 原生音频流，由引擎统一管理
    bool stream_bound = false;                          ///< 音频流是否已绑定到音频设备

    std::atomic<MOE_AudioState> state{ MOE_AudioState::Stoped }; ///< 当前播放状态
    std::atomic<bool> is_active{ false };               ///< 通道是否处于激活播放状态
    std::atomic<float> volume{ MoeAudioCfg::DEFAULT_VOLUME };    ///< 通道音量（跨播放/停止保留）
    std::atomic<uint64_t> read_position{ 0 };           ///< 当前读取帧位置（发布快照）
    std::atomic<uint64_t> samples_played{ 0 };          ///< 已播放帧总数（不是采样点数）
    std::atomic<int> loop_count{ 1 };                   ///< 总循环次数（接口可见；源持有副本用于回绕）

    // seek 超时挂起：seek 超时且原状态为 Playing 时置位；通道保持 Paused，
    // 待命令线程周期轮询确认落地后恢复 Playing。
    std::atomic<uint64_t> pending_seek_gen_{ 0 };       ///< 挂起的 seek 请求序号，0 表示无
    std::atomic<int64_t> seek_hold_deadline_{ 0 };      ///< 挂起截止时间（steady_clock 毫秒），0 表示无

    std::queue<_AudioSyncfunc> sync_queue;              ///< 实时同步回调队列
    std::vector<_AudioSyncfunc> pending_callbacks;      ///< 播放结束时的延迟回调列表
    std::mutex queue_mutex;                             ///< 回调队列访问互斥锁

    EffectChain pre_effects;                            ///< 单通道前置音效处理链

    std::atomic<bool> fade_out_done{ false };           ///< 淡出效果完成标记

    /**
     * @brief 检查当前通道是否具备有效音频数据源
     * @return 存在有效数据返回 true，否则返回 false
     * @note 【音频线程】仅在 state==Playing 时读取。
     */
    bool is_valid() const {
        return source_ && source_->is_valid();
    }

    /**
     * @brief 获取当前播放源裸指针
     * @return 播放源指针
     * @note 只解引用、不增加引用计数，以满足音频线程不触碰引用计数的约束；
     *       生命周期由 source_（shared_ptr 所有权）和“仅 Playing 时读取”的规则保证。
     *       【音频线程】仅在 state==Playing 时读取。
     */
    IPlaybackSource* get_source() const {
        return source_.get();
    }

    /**
     * @brief 清空通道的所有状态与资源，停止播放时调用
     *        重置标识、清空回调队列、复位音效链与播放参数。
     * @note 【调用方持锁：setup_mutex】调用方必须已持有该锁。
     */
    void clear() {
#if USE_STRING_AUDIO_KEY
        audio_key.clear();
#else
        audio_key = -1;
#endif
        source_.reset();
        state.store(MOE_AudioState::Stoped);
        is_active.store(false);
        volume.store(MoeAudioCfg::DEFAULT_VOLUME);  // clear 为全量复位：音量回默认（Play/Stop 不复位）
        read_position.store(0);
        samples_played.store(0);
        loop_count.store(1);
        pending_seek_gen_.store(0);
        seek_hold_deadline_.store(0);
        pre_effects.reset();
        fade_out_done.store(false);

        std::lock_guard<std::mutex> lock(queue_mutex);
        while (!sync_queue.empty()) sync_queue.pop();
        pending_callbacks.clear();
    }
};

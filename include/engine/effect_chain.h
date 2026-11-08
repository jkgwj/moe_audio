/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "engine/audio_effect.h"
#include "core/audio_config.h"
#include <array>
#include <atomic>
#include <memory>

// ========================================================================
// EffectChain — 音频效果链（线程安全，排空-应用模型）
//
// 线程模型：
//   生产者（任意线程，含 SDL 音频设备线程）：
//     add_effect / clear / compact —— 经无锁 MPMC 操作环投递，CAS 入队、
//     永不阻塞音频线程。满环时：非音频线程轻背压后返回 false；
//     音频线程调用方（from_audio_thread=true）立即失败（无负载 op 丢弃，
//     带 fx 的 op 存入私有暂存，由下一次排空处置）。
//   消费者（唯一：SDL 音频设备线程）：
//     drain_and_process —— 每回调开头排空操作环并按提交总序应用，
//     随后遍历生效链处理音频。链结构为设备线程私有，零同步原语。
//   处置回收（命令线程）：
//     reclaim —— 消费处置环并析构退役 fx；音频线程永不析构 fx。
//
// 不变量：
//   1. 链结构运行期唯一触碰者为音频设备线程——链上无任何同步原语；
//   2. 一切变更按操作环总序应用，无交错、无跳过、无丢失；
//   3. 节流消费：某操作所需的处置环空位不足时，停止消费（操作留环），
//      总序原地冻结，空位恢复后按序续传——调用方无需任何时序约定；
//   4. 音频线程路径零锁、零分配、零析构（唯一例外见 .cpp 的兜底注释）。
//
// 生效时机：非音频线程的变更最迟在下一个音频缓冲边界生效；
// 音频线程内（同步回调 / PostMix 中）提交的变更在下一回调生效。
// 链容量 MAX_LIVE：超出后新 ADD 的音效被丢弃（走处置环，不泄漏）。
// ========================================================================
class EffectChain : public AudioEffect {
public:
    EffectChain();
    ~EffectChain() override;

    /**
     * @brief 向链尾追加音效（任意线程）
     * @param fx 音效对象；空指针直接返回 false
     * @param from_audio_thread 调用方是否为 SDL 音频设备线程
     *        （决定满环策略：背压重试 or 私有暂存）
     * @return 成功入队返回 true；满环且背压超时（非音频线程）返回 false
     */
    bool add_effect(std::shared_ptr<AudioEffect> fx,
                    bool from_audio_thread = false);

    /**
     * @brief 清空链上全部音效（任意线程）；音效经处置环由命令线程析构
     * @param from_audio_thread 调用方是否为 SDL 音频设备线程
     *        （满环时：音频线程立即放弃并告警，非音频线程轻背压重试）
     */
    void clear(bool from_audio_thread = false);

    /**
     * @brief 移除全部已完成的音效（任意线程；is_done 判定）
     *        纯内存整理——遍历处理早已跳过完成音效，延迟生效无害
     * @param from_audio_thread 同 clear()
     */
    void compact(bool from_audio_thread = false);

    /**
     * @brief 移除链上全部一次性效果（is_transient() 为真，如淡入淡出）
     *        持续效果（混响/回声/滤波）保留。任意线程提交，经操作环异步应用
     * @param from_audio_thread 调用方是否为 SDL 音频设备线程（满环策略同 clear）
     */
    void remove_transients(bool from_audio_thread = false);

    /**
     * @brief 排空操作环并按序应用，随后处理音频
     *        【仅 SDL 音频设备线程调用】每音频回调一次
     * @param buffer 浮点交织缓冲区，采样值范围 [-1.0, 1.0]，原地修改
     */
    void drain_and_process(float* buffer, int frames, int channels, int sample_rate);

    /**
     * @brief 仅遍历处理（不排空）——基类接口实现
     *        【仅 SDL 音频设备线程调用】
     */
    void process(float* buffer, int frames, int channels, int sample_rate) override;

    /**
     * @brief 复位链上全部音效内部状态
     *        【Play_ex 通道解绑后调用：无并发遍历；不触碰链结构】
     */
    void reset() override;

    /**
     * @brief 回收处置环：析构退役 fx
     *        【仅命令线程调用；模块释放后全停时 destroy_all 替代】
     */
    void reclaim();

    /**
     * @brief 清理全部内容并复位为初始状态（设备已关、命令线程已 join 后调用）
     */
    void destroy_all();

    void set_enabled(bool enabled) override;
    bool is_enabled() const override;

private:
    static constexpr size_t MAX_LIVE   = MoeAudioCfg::FX_MAX_LIVE;   // 链上同时存活上限（值见 audio_config.h）
    static constexpr size_t OP_RING    = MoeAudioCfg::FX_OP_RING;    // 操作环容量（单缓冲周期内的变更请求上限）
    static constexpr size_t RETIRE_CAP = MoeAudioCfg::FX_RETIRE_CAP; // 处置环容量 = MAX_LIVE（整链 CLEAR 的结构上限）
    static constexpr size_t STASH_CAP  = MoeAudioCfg::FX_STASH_CAP;  // 音频线程满环暂存容量

    struct Op {
        enum Type { ADD, CLEAR, COMPACT, REMOVE_TRANSIENT } type = ADD;
        std::shared_ptr<AudioEffect> fx;        // 仅 ADD 携带
    };

    // 有界 MPMC 操作环（Vyukov 算法：槽序号防 ABA，全生产者 CAS 无锁）
    struct Cell {
        std::atomic<uint64_t> seq{ 0 };
        Op op;
    };

    // 生效链（音频设备线程私有，零同步）
    std::array<std::shared_ptr<AudioEffect>, MAX_LIVE> live_;
    size_t live_count_ = 0;

    std::array<Cell, OP_RING> ops_;
    std::atomic<uint64_t> enq_pos_{ 0 };        // 生产者推进
    std::atomic<uint64_t> deq_pos_{ 0 };        // 消费者推进

    // 处置环：SPSC（生产=音频线程，消费=命令线程）
    std::array<std::shared_ptr<AudioEffect>, RETIRE_CAP> retire_;
    std::atomic<uint64_t> ret_head_{ 0 };
    std::atomic<uint64_t> ret_tail_{ 0 };

    // 音频线程满环暂存（设备线程私有；排空时统一移交处置环）
    std::array<std::shared_ptr<AudioEffect>, STASH_CAP> drop_stash_;
    size_t stash_count_ = 0;

    bool enabled_ = true;

    /** 入队一条操作；满环返回 false（不阻塞） */
    bool enqueue(Op& op);

    /** 判定队首操作当前是否可应用（不消费）；用于节流 */
    bool applicable(uint64_t pos) const;

    /** 应用一条已取出的操作（仅音频设备线程） */
    void apply(Op& op);

    /** 处置环剩余空位数（仅音频设备线程调用） */
    size_t retire_free() const;

    /** 将 fx 移入处置环，交由命令线程析构（调用前须确保有空位） */
    void dispose(std::shared_ptr<AudioEffect> fx);
};

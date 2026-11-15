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
//   生产者（任意线程，含【音频线程】）：
//     add_effect / clear / compact —— 经无锁多生产者多消费者（MPMC）操作环投递，
//     以 CAS 入队，永不阻塞音频线程。满环时：非音频线程短暂重试后返回 false；
//     音频线程调用方（from_audio_thread=true）立即失败（不带音效对象的操作直接丢弃，
//     带音效对象的操作存入线程私有暂存，由下一次排空移交回收队列）。
//   消费者（唯一：【音频线程】）：
//     drain_and_process —— 每次回调开头排空操作环，按提交顺序应用，
//     随后遍历生效音效列表处理音频。列表结构为音频线程私有，不加任何同步原语。
//   回收（命令线程）：
//     reclaim —— 消费回收队列并析构退役音效对象；音频线程永不析构音效对象。
//
// 不变量：
//   1. 运行期间只有音频线程访问生效音效列表——列表上无任何同步原语；
//   2. 所有变更按操作环中的提交顺序应用，无交错、无跳过、无丢失；
//   3. 限速消费：某个操作所需的回收队列空位不足时停止消费，操作留在环中，
//      提交顺序暂停推进；空位恢复后按序继续——调用方无需额外的时序约定；
//   4. 音频线程路径不加锁、不分配内存、不析构对象（唯一例外见
//      EffectChain::add_effect 的满环处理说明）。
//
// 生效时机：非音频线程的变更最迟在下一个音频缓冲边界生效；
// 音频线程内（同步回调 / PostMix 中）提交的变更在下一回调生效。
// 容量 MAX_LIVE：超出后新加入的音效会被丢弃（经回收队列释放，不会泄漏）。
// ========================================================================
class EffectChain : public AudioEffect {
public:
    EffectChain();
    ~EffectChain() override;

    /**
     * @brief 向链尾追加音效（任意线程）
     * @param fx 音效对象；空指针直接返回 false
     * @param from_audio_thread 调用方是否为【音频线程】
     *        （决定满环策略：背压重试 or 私有暂存）
     * @return 成功入队返回 true；满环且背压超时（非音频线程）返回 false
     */
    bool add_effect(std::shared_ptr<AudioEffect> fx,
                    bool from_audio_thread = false);

    /**
     * @brief 清空链上全部音效（任意线程）；音效经回收队列由命令线程析构
     * @param from_audio_thread 调用方是否为【音频线程】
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
     * @param from_audio_thread 调用方是否为【音频线程】（满环策略同 clear）
     */
    void remove_transients(bool from_audio_thread = false);

    /**
     * @brief 排空操作环并按序应用，随后处理音频
     * @param buffer 浮点交织缓冲区，采样值范围 [-1.0, 1.0]，原地修改
     * @param frames 帧数
     * @param channels 声道数
     * @param sample_rate 采样率
     * @note 【音频线程】调用，每次音频回调一次。
     */
    void drain_and_process(float* buffer, int frames, int channels, int sample_rate);

    /**
     * @brief 仅遍历处理（不排空），基类接口实现
     * @note 【音频线程】调用。
     */
    void process(float* buffer, int frames, int channels, int sample_rate) override;

    /**
     * @brief 复位链上全部音效的内部状态
     * @note Play_ex 在通道解绑后调用：无并发遍历，不触碰链结构。
     */
    void reset() override;

    /**
     * @brief 回收退役音效：消费回收队列并析构其中对象
     * @note 【命令线程】调用；模块释放后全停时由 destroy_all() 替代。
     */
    void reclaim();

    /**
     * @brief 清理全部内容并复位为初始状态（设备已关、命令线程已 join 后调用）
     */
    void destroy_all();

    void set_enabled(bool enabled) override;
    bool is_enabled() const override;

private:
    static constexpr size_t MAX_LIVE   = MoeAudioCfg::FX_MAX_LIVE;   ///< 链上同时存活的音效上限
    static constexpr size_t OP_RING    = MoeAudioCfg::FX_OP_RING;    ///< 操作环容量（单缓冲周期内的变更请求上限）
    static constexpr size_t RETIRE_CAP = MoeAudioCfg::FX_RETIRE_CAP; ///< 回收队列容量，等于 MAX_LIVE（整链 CLEAR 的结构上限）
    static constexpr size_t STASH_CAP  = MoeAudioCfg::FX_STASH_CAP;  ///< 音频线程满环时的线程私有暂存容量

    struct Op {
        enum Type { ADD, CLEAR, COMPACT, REMOVE_TRANSIENT } type = ADD;
        std::shared_ptr<AudioEffect> fx;        // 仅 ADD 携带
    };

    // 有界多生产者多消费者操作环（Vyukov 算法：槽序号防止 ABA，生产者以 CAS 无锁入队）
    struct Cell {
        std::atomic<uint64_t> seq{ 0 };          ///< 槽序号
        Op op;                                   ///< 操作负载
    };

    // 生效音效列表（音频线程私有，不加同步）
    std::array<std::shared_ptr<AudioEffect>, MAX_LIVE> live_;
    size_t live_count_ = 0;

    std::array<Cell, OP_RING> ops_;
    std::atomic<uint64_t> enq_pos_{ 0 };        ///< 生产者推进位置
    std::atomic<uint64_t> deq_pos_{ 0 };        ///< 消费者推进位置

    // 回收队列：单生产者单消费者（音频线程生产，命令线程消费）
    std::array<std::shared_ptr<AudioEffect>, RETIRE_CAP> retire_;
    std::atomic<uint64_t> ret_head_{ 0 };       ///< 命令线程消费位置
    std::atomic<uint64_t> ret_tail_{ 0 };       ///< 音频线程生产位置

    // 音频线程满环时的线程私有暂存；排空时统一移交回收队列
    std::array<std::shared_ptr<AudioEffect>, STASH_CAP> drop_stash_;
    size_t stash_count_ = 0;

    bool enabled_ = true;

    /** 入队一条操作；满环返回 false（不阻塞） */
    bool enqueue(Op& op);

    /** @brief 判断队首操作当前是否可以应用（不取出），用于限速 */
    bool applicable(uint64_t pos) const;

    /** @brief 应用一条已取出的操作（仅【音频线程】） */
    void apply(Op& op);

    /** @brief 回收队列的剩余空位数（仅【音频线程】调用） */
    size_t retire_free() const;

    /** @brief 将音效移入回收队列，交由命令线程析构（调用前须确保有空位） */
    void dispose(std::shared_ptr<AudioEffect> fx);
};

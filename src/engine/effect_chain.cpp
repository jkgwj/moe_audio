// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "engine/effect_chain.h"
#include "LL_MOE_LOG.h"
#include <chrono>
#include <thread>

// ═══════════════════════════════════════════════
// 构造 / 生命周期
// ═══════════════════════════════════════════════

EffectChain::EffectChain() {
    // Vyukov 环初始化：槽 i 的序号从 i 起步（防 ABA 的世代基准）
    for (size_t i = 0; i < OP_RING; ++i) {
        ops_[i].seq.store(i, std::memory_order_relaxed);
    }
}

EffectChain::~EffectChain() = default;

// ═══════════════════════════════════════════════
// 生产者路径（任意线程，含音频设备线程）
// ═══════════════════════════════════════════════

bool EffectChain::enqueue(Op& op) {
    uint64_t pos = enq_pos_.load(std::memory_order_relaxed);
    for (;;) {
        Cell& cell = ops_[pos % OP_RING];
        uint64_t seq = cell.seq.load(std::memory_order_acquire);
        int64_t dif = static_cast<int64_t>(seq) - static_cast<int64_t>(pos);

        if (dif == 0) {
            // 槽空闲且属于本位置：CAS 认领（失败时 pos 被更新为最新值，重试）
            if (enq_pos_.compare_exchange_weak(pos, pos + 1,
                                               std::memory_order_release,
                                               std::memory_order_relaxed)) {
                cell.op = std::move(op);                          // 写负载（仅本槽）
                cell.seq.store(pos + 1, std::memory_order_release); // 发布
                return true;
            }
        }
        else if (dif < 0) {
            return false;                                        // 环满
        }
        else {
            pos = enq_pos_.load(std::memory_order_relaxed);      // 他人已推进
        }
    }
}

bool EffectChain::add_effect(std::shared_ptr<AudioEffect> fx,
                             bool from_audio_thread) {
    if (!fx) return false;

    Op op;
    op.type = Op::ADD;
    op.fx = std::move(fx);

    if (enqueue(op)) return true;

    if (!from_audio_thread) {
        // 非音频线程：轻背压。操作环每缓冲周期必然排空，
        // 正常一两次重试即可入队
        for (int i = 0; i < MoeAudioCfg::FX_BACKPRESSURE_RETRIES; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(MoeAudioCfg::FX_BACKPRESSURE_MS));
            if (enqueue(op)) return true;
        }
        return false;
    }

    // 音频线程：不阻塞、不重试。带负载的 op 存入私有暂存，
    // 由下一次排空移交处置环（命令线程析构）
    if (stash_count_ < STASH_CAP) {
        drop_stash_[stash_count_++] = std::move(op.fx);
        return true;
    }

    // 唯一 RT 兜底：操作环与暂存双重全满（需单缓冲周期 64 个未消费 op
    // 且 8 次回调内投递失败叠加，现实不可达）——直接析构并留痕。
    // 此为本类唯一允许音频线程析构对象的路径。
    LL_MOE_CORE_ERROR("EffectChain::add_effect: 操作环与暂存均满，音效被丢弃");
    return false;
}

void EffectChain::clear(bool from_audio_thread) {
    Op op;
    op.type = Op::CLEAR;

    if (enqueue(op)) return;

    if (!from_audio_thread) {
        for (int i = 0; i < MoeAudioCfg::FX_BACKPRESSURE_RETRIES; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(MoeAudioCfg::FX_BACKPRESSURE_MS));
            if (enqueue(op)) return;
        }
    }
    LL_MOE_CORE_ERROR("EffectChain::clear: 操作环满，清空操作未提交");
}

void EffectChain::compact(bool from_audio_thread) {
    Op op;
    op.type = Op::COMPACT;

    if (enqueue(op)) return;

    if (!from_audio_thread) {
        for (int i = 0; i < MoeAudioCfg::FX_BACKPRESSURE_RETRIES; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(MoeAudioCfg::FX_BACKPRESSURE_MS));
            if (enqueue(op)) return;
        }
    }
    LL_MOE_CORE_ERROR("EffectChain::compact: 操作环满，整理操作未提交");
}

void EffectChain::remove_transients(bool from_audio_thread) {
    Op op;
    op.type = Op::REMOVE_TRANSIENT;

    if (enqueue(op)) return;

    if (!from_audio_thread) {
        for (int i = 0; i < MoeAudioCfg::FX_BACKPRESSURE_RETRIES; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(MoeAudioCfg::FX_BACKPRESSURE_MS));
            if (enqueue(op)) return;
        }
    }
    LL_MOE_CORE_ERROR("EffectChain::remove_transients: 操作环满，移除一次性效果未提交");
}

// ═══════════════════════════════════════════════
// 消费者路径（仅 SDL 音频设备线程）
// ═══════════════════════════════════════════════

size_t EffectChain::retire_free() const {
    uint64_t used = ret_tail_.load(std::memory_order_relaxed)
                  - ret_head_.load(std::memory_order_acquire);
    return RETIRE_CAP - static_cast<size_t>(used);
}

void EffectChain::dispose(std::shared_ptr<AudioEffect> fx) {
    // 前置不变量：调用方（节流判定/暂存移交）已确保处置环有空位
    uint64_t t = ret_tail_.load(std::memory_order_relaxed);
    retire_[t % RETIRE_CAP] = std::move(fx);
    ret_tail_.store(t + 1, std::memory_order_release);
}

bool EffectChain::applicable(uint64_t pos) const {
    // 读队首操作类型而不消费：槽负载在 seq 发布后稳定，
    // 且消费者未推进 deq_pos 前生产者无法复用该槽
    const Cell& cell = ops_[pos % OP_RING];

    switch (cell.op.type) {
    case Op::ADD:
        // 直接上链无需空位；链满丢弃则需要 1 个处置位
        return live_count_ < MAX_LIVE || retire_free() >= 1;

    case Op::CLEAR:
        // 整链移交需要 live_count_ 个处置位
        return retire_free() >= live_count_;

    case Op::COMPACT: {
        size_t done = 0;
        for (size_t i = 0; i < live_count_; ++i) {
            if (live_[i]->is_done()) ++done;
        }
        return retire_free() >= done;
    }

    case Op::REMOVE_TRANSIENT: {
        size_t transient = 0;
        for (size_t i = 0; i < live_count_; ++i) {
            if (live_[i]->is_transient()) ++transient;
        }
        return retire_free() >= transient;
    }
    }
    return true;
}

void EffectChain::apply(Op& op) {
    switch (op.type) {
    case Op::ADD:
        if (live_count_ < MAX_LIVE) {
            live_[live_count_++] = std::move(op.fx);
        }
        else {
            dispose(std::move(op.fx));   // 链满：音效经处置环丢弃，不泄漏
        }
        break;

    case Op::CLEAR:
        for (size_t i = 0; i < live_count_; ++i) {
            dispose(std::move(live_[i]));
        }
        live_count_ = 0;
        break;

    case Op::COMPACT: {
        // 原位双指针整理：shared_ptr 移动不触碰引用计数
        size_t w = 0;
        for (size_t r = 0; r < live_count_; ++r) {
            if (live_[r]->is_done()) {
                dispose(std::move(live_[r]));
            }
            else {
                live_[w++] = std::move(live_[r]);
            }
        }
        live_count_ = w;
        break;
    }

    case Op::REMOVE_TRANSIENT: {
        // 移除一次性效果（淡入/淡出），保留持续效果（混响/回声/滤波）
        size_t w = 0;
        for (size_t r = 0; r < live_count_; ++r) {
            if (live_[r]->is_transient()) {
                dispose(std::move(live_[r]));
            }
            else {
                live_[w++] = std::move(live_[r]);
            }
        }
        live_count_ = w;
        break;
    }
    }
}

void EffectChain::drain_and_process(float* buffer, int frames,
                                    int channels, int sample_rate) {
    // ① 暂存移交处置环（空位不足则留到下轮——暂存为设备线程私有）
    size_t kept = 0;
    for (size_t i = 0; i < stash_count_; ++i) {
        if (retire_free() >= 1) {
            dispose(std::move(drop_stash_[i]));
        }
        else {
            drop_stash_[kept++] = std::move(drop_stash_[i]);
        }
    }
    stash_count_ = kept;

    // ② 节流消费操作环：
    //    可应用性判定必须在推进 deq_pos 之前——判不可应用即停止，
    //    操作留环、总序原地冻结，下轮从断点续传（环未消费即未丢失）
    for (;;) {
        uint64_t pos = deq_pos_.load(std::memory_order_relaxed);
        Cell& cell = ops_[pos % OP_RING];
        uint64_t seq = cell.seq.load(std::memory_order_acquire);
        int64_t dif = static_cast<int64_t>(seq) - static_cast<int64_t>(pos + 1);

        if (dif < 0) break;                    // 环空
        if (dif > 0) continue;                 // 与生产者推进竞争，重读
        if (!applicable(pos)) break;           // 节流：op 留环

        if (!deq_pos_.compare_exchange_weak(pos, pos + 1,
                                            std::memory_order_acquire,
                                            std::memory_order_relaxed)) {
            continue;
        }
        Op op = std::move(cell.op);            // 取负载（消费确立，单消费者无竞争）
        cell.seq.store(pos + OP_RING, std::memory_order_release);  // 归还槽位
        apply(op);
    }

    // ③ 遍历处理（此刻链为设备线程私有结构）
    process(buffer, frames, channels, sample_rate);
}

void EffectChain::process(float* buffer, int frames,
                           int channels, int sample_rate) {
    if (!enabled_ || !buffer || frames <= 0) return;

    for (size_t i = 0; i < live_count_; ++i) {
        AudioEffect* fx = live_[i].get();
        // is_done 音效跳过：完成型（淡入淡出）效果保持末段输出无变化，
        // 跳过等价于继续乘 1.0；亦使 compact 的延迟应用无听感差异
        if (fx->is_enabled() && !fx->is_done()) {
            fx->process(buffer, frames, channels, sample_rate);
        }
    }
}

void EffectChain::reset() {
    // Play_ex 在通道解绑后调用：无并发遍历；不触碰链结构，仅复位音效状态。
    // 跳过已完成（done）的音效：已完成的效果应交给 compact 移除（消费），
    // 而非重新武装——否则淡出/淡入类一次性效果会在下次播放被复位后二次
    // 触发（例：FadeOutEffect 重新淡出并再次停止通道）
    for (size_t i = 0; i < live_count_; ++i) {
        if (!live_[i]->is_done()) {
            live_[i]->reset();
        }
    }
}

// ═══════════════════════════════════════════════
// 回收与全清
// ═══════════════════════════════════════════════

void EffectChain::reclaim() {
    // 仅命令线程调用：析构退役 fx 的末引用在此线程释放（音频线程永不析构）
    uint64_t h = ret_head_.load(std::memory_order_relaxed);
    uint64_t t = ret_tail_.load(std::memory_order_acquire);
    while (h < t) {
        retire_[h % RETIRE_CAP] = nullptr;
        ++h;
    }
    ret_head_.store(h, std::memory_order_release);
}

void EffectChain::destroy_all() {
    // 仅在设备已关、命令线程已 join 后调用（模块释放流程），无任何并发。
    // 复位为初始状态以支持 Free 后再次 Init 复用本对象。
    for (size_t i = 0; i < OP_RING; ++i) {
        ops_[i].op = Op{};                     // 清未提交操作的负载
    }
    enq_pos_.store(0, std::memory_order_relaxed);
    deq_pos_.store(0, std::memory_order_relaxed);
    for (size_t i = 0; i < OP_RING; ++i) {
        ops_[i].seq.store(i, std::memory_order_relaxed);   // Vyukov 世代复位
    }

    for (size_t i = 0; i < live_count_; ++i) {
        live_[i] = nullptr;
    }
    live_count_ = 0;

    for (size_t i = 0; i < stash_count_; ++i) {
        drop_stash_[i] = nullptr;
    }
    stash_count_ = 0;

    uint64_t h = ret_head_.load(std::memory_order_relaxed);
    uint64_t t = ret_tail_.load(std::memory_order_relaxed);
    while (h < t) {
        retire_[h % RETIRE_CAP] = nullptr;
        ++h;
    }
    ret_head_.store(0, std::memory_order_relaxed);
    ret_tail_.store(0, std::memory_order_relaxed);
}

void EffectChain::set_enabled(bool enabled) {
    enabled_ = enabled;
}

bool EffectChain::is_enabled() const {
    return enabled_;
}

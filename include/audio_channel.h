#pragma once
#include "audio_types.h"
#include "audio_config.h"
#include "audio_base.h"
#include "effect_chain.h"
#include "audio_data/stream_cursor.h"
#include <SDL3/SDL_audio.h>
#include <atomic>
#include <queue>
#include <mutex>
#include <memory>

// ========================================================================
// AudioChannel — 音频播放通道
//
// 对应独立的声音播放槽位，引擎统一管理内部 SDL_AudioStream 生命周期。
// 数据源统一为 IStreamCursor 游标（位置 + 顺序读 + seek）：
// 1. 共享PCM：PcmCursor 包装 shared_ptr<PCMAudioData> + 帧索引，多通道共享资产；
// 2. 独占流式：StreamAudioData clone（本身即游标），通道持有所有权。
// 集成播放状态、音量、循环、同步回调、单通道音效链、淡出标记等能力。
//
// 字段同步规则：
//   audio_key / cursor_ 两个数据字段的一切非音频线程读写必须在 setup_mutex 下
//   进行（命令线程与同步通道 API 的写者串行化）；
//   音频回调线程禁止获取 setup_mutex，其对 cursor_ 的读取依赖状态协议
//   （仅在 state==Playing 时解引用，字段先于状态写入）——get_cursor() 返回裸指针，
//   零引用计数，保音频线程硬约束。
//   原子量字段（state/is_active/volume/read_position/循环）不受 setup_mutex 约束。
//   read_position 是"发布快照"：音频线程每回调写 cursor->position()，跨线程只读。
//   全库锁层级：map_mutex_ → cache_mutex_ → setup_mutex → {queue_mutex, 设备锁}。
// ========================================================================
struct AudioChannel {
    AudioKey audio_key;                                 // 音频资源唯一标识

    // 数据游标：统一 seek/read 语义，游标拥有唯一权威位置
    std::shared_ptr<IStreamCursor> cursor_;

    // 数据字段（audio_key/cursor_）的写者串行化锁：
    // 持有者为命令线程与同步通道 API 调用线程；音频回调线程永不获取
    std::mutex setup_mutex;

    SDL_AudioStream* stream = nullptr;                  // SDL原生音频流，由引擎统一管理
    bool stream_bound = false;                          // 标记音频流是否已绑定音频设备

    std::atomic<MOE_AudioState> state{ MOE_AudioState::Stoped }; // 当前播放状态
    std::atomic<bool> is_active{ false };               // 通道是否处于激活播放状态
    std::atomic<float> volume{ MoeAudioCfg::DEFAULT_VOLUME }; // 轨道音量（跨播放/停止保留）
    std::atomic<uint64_t> read_position{ 0 };            // 当前读取帧位置
    std::atomic<uint64_t> samples_played{ 0 };          // 已播放采样总数
    std::atomic<int> loop_count{ 1 };                   // 总循环次数
    std::atomic<int> current_loop{ 0 };                 // 当前循环次数

    std::queue<_AudioSyncfunc> sync_queue;              // 实时同步回调队列
    std::vector<_AudioSyncfunc> pending_callbacks;      // 播放结束延迟回调列表
    std::mutex queue_mutex;                             // 回调队列访问互斥锁

    EffectChain pre_effects;                            // 单通道前置音效处理链

    std::atomic<bool> fade_out_done{ false };           // 淡出效果完成标记

    /**
     * @brief 检查当前通道是否具备有效音频数据源
     *        【音频线程仅在 state==Playing 协议下读取】
     * @return 存在有效数据返回 true，否则返回 false
     */
    bool is_valid() const {
        return cursor_ && cursor_->is_valid();
    }

    /**
     * @brief 获取当前数据游标裸指针
     *        仅解引用、不增引用计数——音频回调线程零引用计数操作；
     *        生命周期由 cursor_（shared_ptr 所有权）+ 状态协议保证
     *        【音频线程仅在 state==Playing 协议下读取】
     * @return 数据游标指针
     */
    IStreamCursor* get_cursor() const {
        return cursor_.get();
    }

    /**
     * @brief 清空通道所有状态与资源，停止播放时调用
     * 重置标识、清空回调队列、复位音效链与播放参数
     * 【调用方必须已持有 setup_mutex（数据字段写）】
     */
    void clear() {
#if USE_STRING_AUDIO_KEY
        audio_key.clear();
#else
        audio_key = -1;
#endif
        cursor_.reset();
        state.store(MOE_AudioState::Stoped);
        is_active.store(false);
        volume.store(MoeAudioCfg::DEFAULT_VOLUME);  // clear 为全量复位：音量回默认（Play/Stop 不复位）
        read_position.store(0);
        samples_played.store(0);
        loop_count.store(1);
        current_loop.store(0);
        pre_effects.reset();
        fade_out_done.store(false);

        std::lock_guard<std::mutex> lock(queue_mutex);
        while (!sync_queue.empty()) sync_queue.pop();
        pending_callbacks.clear();
    }
};
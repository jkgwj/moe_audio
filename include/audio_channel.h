#pragma once
#include "audio_types.h"
#include "audio_base.h"
#include "effect_chain.h"
#include "audio_data/stream_audio_data.h"
#include <SDL3/SDL_audio.h>
#include <atomic>
#include <queue>
#include <mutex>
#include <memory>

// 音频通道: 表示一个正在播放或可播放的声音槽位
// 每个 channel 持有独立的 SDL_AudioStream (预创建，引擎管理生命周期)
// 音频数据源分两种:
//   shared_audio_data: PCMAudioData 共享指针 (缓存中一份，多 channel 可同时读取)
//   stream_data: 流式数据独占所有权 (每次 Play 创建新实例)
struct AudioChannel {
    // 资源标识
    AudioKey audio_key;

    // 音频数据源
    AudioBase* shared_audio_data = nullptr;         // PCMAudioData (共享，不拥有)
    std::unique_ptr<StreamAudioData> stream_data;   // 流式数据 (独占所有权)

    // SDL 音频流 (预创建，引擎统一管理，不拥有)
    SDL_AudioStream* stream = nullptr;
    bool stream_bound = false;  // 当前是否已绑定到设备

    // 播放状态
    std::atomic<MOE_AudioState> state{ MOE_AudioState::Stoped };
    std::atomic<bool> is_active{ false };
    std::atomic<float> volume{ 1.0f };
    std::atomic<uint64_t> read_position{ 0 };
    std::atomic<uint64_t> samples_played{ 0 };
    std::atomic<int> loop_count{ 1 };
    std::atomic<int> current_loop{ 0 };

    // 同步回调
    std::queue<_AudioSyncfunc> sync_queue;
    std::vector<_AudioSyncfunc> pending_callbacks;  // 负数回调 (播放结束时触发)
    std::mutex queue_mutex;

    // Per-channel 效果链 (在 SDL stream GetCallback 中应用)
    EffectChain pre_effects;

    // 淡出完成标记 (FadeOutEffect 回调设置，引擎检查后暂停)
    std::atomic<bool> fade_out_done{ false };

    // 检查该 channel 当前是否有有效的音频数据
    bool is_valid() const {
        if (shared_audio_data) {
            return shared_audio_data->is_valid();
        }
        if (stream_data) {
            return stream_data->is_valid();
        }
        return false;
    }

    // 获取当前活跃的 AudioBase (不管哪种类型)
    AudioBase* get_active_data() const {
        if (stream_data) return stream_data.get();
        return shared_audio_data;
    }

    // 清理 channel 状态 (停止播放时调用)
    void clear() {
#if USE_STRING_AUDIO_KEY
        audio_key.clear();
#else
        audio_key = -1;
#endif
        shared_audio_data = nullptr;
        stream_data.reset();
        state.store(MOE_AudioState::Stoped);
        is_active.store(false);
        volume.store(1.0f);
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

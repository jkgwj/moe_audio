#pragma once
#include <SDL3/SDL.h>
#include <functional>
#include <queue>
#include <string>

// 音频资源键类型: 0=int, 1=string
#define USE_STRING_AUDIO_KEY 0

#if USE_STRING_AUDIO_KEY
using AudioKey = std::string;
#else
using AudioKey = int;
#endif

// 音频播放状态
enum class MOE_AudioState {
    NotLoaded,  // 引擎内不存在该资源 (未缓存、未播放过)
    Playing,    // 正在播放
    Paused,     // 已暂停 (进度保留)
    Stoped,     // 已停止 (进度重置)
    Completed,  // 播放完成 (进度停留在末尾)
    Error       // 异常状态
};

// 定时同步回调
struct _AudioSyncfunc {
    int ms = 0;                      // >=0: 定时回调, <0: 播放结束回调
    std::function<void()> call_back; // 回调函数

    _AudioSyncfunc() = default;
    _AudioSyncfunc(int _ms, std::function<void()> _cb)
        : ms(_ms), call_back(std::move(_cb)) {}
};

// 音频信息 (附加在 AudioBase 上)
struct MOE_AudioInfo {
    bool is_cover = false;                       // true: 同一 channel 新播放可打断旧播放
    std::queue<_AudioSyncfunc> sync_func_queue;  // 回调队列

    void add_sync(int ms, std::function<void()> call_back) {
        sync_func_queue.push({ms, std::move(call_back)});
    }

    void set_can_cover(bool val) {
        is_cover = val;
    }
};

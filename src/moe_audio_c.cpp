// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

// moe_audio_c.cpp — C API 接口层实现（全库唯一 extern "C" 实现单元）
//
// 全部函数转发到 C++ 引擎，无独立业务逻辑。守卫与校验只做三件事：
// 初始化状态（g_initialized）、参数合法性、音频线程调用检查。错误经
// set_error() 写入线程局部错误串，供 moe_audio_get_last_error() 读取。
//
// 守卫设计说明：不使用 MoeAudio::GetEngine() 判定初始化状态——
// 引擎单例内存常驻、指针语义易漂；本层自有 g_initialized 为唯一状态依据。

#include "moe_audio_c.h"
#include "moe_audio.h"
#include "engine/audio_engine.h"
#include "resource/audio_data_manager.h"
#include "core/audio_config.h"
#include "engine/effects/echo_effect.h"
#include "engine/effects/reverb_effect.h"
#include "engine/effects/lowpass_effect.h"
#include "engine/effects/highpass_effect.h"
#include "engine/effects/fade_in_effect.h"
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>

namespace {

std::atomic<bool> g_initialized{ false };   // C 层初始化状态依据
std::atomic<bool> g_reloading{ false };     // 热更新窗口标志（g_initialized 在窗口内为 false）
std::mutex g_lifecycle_mutex;               // 生命周期组串行（init/free/suspend/resume/热更新）
thread_local std::string g_last_error;      // 线程局部错误描述

void set_error(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    char buf[512];
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    g_last_error = buf;
}

// 键有效性：NULL/空串拒绝（空串是引擎通道"未占用"哨兵，必须保留）
bool valid_key(const char* key) {
    return key != nullptr && key[0] != '\0';
}

bool valid_channel(int32_t ch) {
    return ch >= 0 && ch < MoeAudioCfg::MAX_CHANNELS;
}

// 初始化守卫：失败时已写错误串，返回 nullptr
AudioEngine* eng_or_error() {
    if (!g_initialized.load()) {
        set_error("引擎未初始化");
        return nullptr;
    }
    return MoeAudio::GetEngine();
}

AudioDataManager* mgr_or_error() {
    if (!g_initialized.load()) {
        set_error("引擎未初始化");
        return nullptr;
    }
    return MoeAudio::GetManager();
}

// key 维度值查询共通前置：键必须已注册（清单静态，无 TOCTOU）
moe_audio_result check_key_registered(AudioEngine* e, const char* key) {
    AudioDataManager* mgr = MoeAudio::GetManager();
    if (!mgr || !mgr->is_loaded(key)) {
        set_error("键未在资源清单中注册: %s", key);
        return MOE_AUDIO_ERR_KEY_NOT_FOUND;
    }
    return MOE_AUDIO_OK;
}

// 音效添加的共通前置：键必须在某个通道上播放（引擎对未播放的键直接丢弃）
moe_audio_result check_key_playing(AudioEngine* e, const char* key) {
    if (e->get_channel(key) == -1) {
        set_error("键不在任何通道上播放，音效无处附着: %s", key);
        return MOE_AUDIO_ERR_NOT_PLAYING;
    }
    return MOE_AUDIO_OK;
}

// 音频线程调用检查：设备级/生命周期函数在【音频线程】内调用时拒绝
// （SDL 设备函数内部取设备锁，音频线程拿锁会形成优先级反转）
// 初始化之前与 free 拆除之后音频线程必然不存在，直接放行——同时避免在 init
// 路径上过早构造引擎单例。热更新窗口内 g_initialized 为 false 但音频回调仍存在，
// 必须照常拒绝，否则回调会阻塞在生命周期锁上，与重载方的流解绑等待互等。
moe_audio_result reject_audio_thread() {
    if (!g_initialized.load() && !g_reloading.load()) {
        return MOE_AUDIO_OK;
    }
    AudioEngine* engine = MoeAudio::GetEngine();
    if (engine != nullptr && engine->IsAudioThread()) {
        set_error("音频回调线程内禁止调用设备级/生命周期函数");
        return MOE_AUDIO_ERR_WRONG_THREAD;
    }
    return MOE_AUDIO_OK;
}

// 热更新共通实现：软/硬两种模式共享生命周期守卫与错误语义
moe_audio_result reload_impl(const char* manifest_path, bool hard) {
    moe_audio_result gate = reject_audio_thread();
    if (gate != MOE_AUDIO_OK) return gate;

    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);

    if (!g_initialized.load()) {
        set_error("引擎未初始化");
        return MOE_AUDIO_ERR_NOT_INITIALIZED;
    }

    std::string path = (manifest_path != nullptr && manifest_path[0] != '\0')
        ? std::string(manifest_path)
        : MoeAudio::LastManifestPath();
    if (path.empty()) {
        set_error("未指定清单路径，且没有上次成功加载的路径可复用");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }

    // 窗口内其余 C 调用统一按未初始化拒绝；C++ 层不依赖该标志。
    // g_reloading 与 g_initialized 同时为 false 之外的组合保证：
    // 音频线程检查在窗口内仍然生效（见 reject_audio_thread）
    g_reloading.store(true);
    g_initialized.store(false);

    const bool ok = hard ? MoeAudio::RestartAndReload(path)
                         : MoeAudio::ReloadRegistry(path);

    // 软更新失败时引擎仍可用（旧注册表保留）；硬更新在“清单校验失败”时
    // 也不会碰引擎，因此以引擎是否仍在运行判断模块是否已拆除：
    // 只有真正拆除（Restart/Commit 失败）才保持未初始化，等待宿主 init 恢复。
    AudioEngine* engine = MoeAudio::GetEngine();
    if (ok || !hard || (engine && engine->IsRunning())) {
        g_initialized.store(true);
    }
    // 最后清除窗口标志：保证音频线程检查一直生效到状态落定
    g_reloading.store(false);

    if (!ok) {
        set_error("%s失败: %s", hard ? "硬更新" : "软更新", path.c_str());
        return MOE_AUDIO_ERR_FAILED;
    }
    return MOE_AUDIO_OK;
}

} // namespace

extern "C" {

// ======== 生命周期 ========

moe_audio_result moe_audio_init(const char* manifest_path, const char* unpack_key) {
    // 线程检查必须在拿锁之前：音频线程被拒绝时不能阻塞在生命周期互斥锁上
    moe_audio_result gate = reject_audio_thread();
    if (gate != MOE_AUDIO_OK) return gate;

    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);

    if (!valid_key(manifest_path)) {
        set_error("manifest_path 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    if (g_initialized.load()) {
        set_error("引擎已初始化，请先 moe_audio_free");
        return MOE_AUDIO_ERR_FAILED;
    }

    AudioEngine* e = MoeAudio::Init(manifest_path, unpack_key ? unpack_key : "");
    if (!e) {
        set_error("引擎初始化失败: %s", manifest_path);
        return MOE_AUDIO_ERR_FAILED;
    }

    g_initialized.store(true);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_free(void) {
    moe_audio_result gate = reject_audio_thread();
    if (gate != MOE_AUDIO_OK) return gate;

    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);

    if (!g_initialized.load()) {
        return MOE_AUDIO_OK;  // 幂等
    }

    // 提前翻转：拆除期间其余 C 函数立即干净拒绝（而非竞争半拆引擎）。
    // 结构安全前提：C++ 层从不回调 C API（g_initialized 对 C++ 无法访问），
    // free 全路径仅调用 C++ 方法与 SDL/日志库
    g_initialized.store(false);

    MoeAudio::Free();
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_reload_registry(const char* manifest_path) {
    return reload_impl(manifest_path, false);
}

moe_audio_result moe_audio_restart_and_reload(const char* manifest_path) {
    return reload_impl(manifest_path, true);
}

moe_audio_result moe_audio_update(int64_t delta_ms) {
    moe_audio_result gate = reject_audio_thread();
    if (gate != MOE_AUDIO_OK) return gate;

    // try_lock 跳拍：init/free/热更新进行中时放弃本拍并返回 OK，
    // 宿主持任意线程周期调用也不会阻塞（拆除/常驻解码可长达数百毫秒）。
    // 必须先于初始化检查：热更新窗口内 g_initialized 为 false，本接口应静默跳过
    if (!g_lifecycle_mutex.try_lock()) {
        return MOE_AUDIO_OK;
    }

    // 拿到锁后 double-check：free 可能在 try_lock 之前已完整执行并翻转变量
    if (!g_initialized.load()) {
        g_lifecycle_mutex.unlock();
        set_error("引擎未初始化");
        return MOE_AUDIO_ERR_NOT_INITIALIZED;
    }

    AudioDataManager* mgr = MoeAudio::GetManager();
    if (mgr) {
        mgr->update(static_cast<long long>(delta_ms));
    }
    g_lifecycle_mutex.unlock();
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_suspend_all(void) {
    moe_audio_result gate = reject_audio_thread();
    if (gate != MOE_AUDIO_OK) return gate;

    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);

    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    e->Suspend();
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_resume_all(void) {
    moe_audio_result gate = reject_audio_thread();
    if (gate != MOE_AUDIO_OK) return gate;

    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);

    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    e->Resume();
    return MOE_AUDIO_OK;
}

bool moe_audio_is_suspended(void) {
    if (!g_initialized.load()) return false;
    return AudioEngine::Instance()->IsSuspended();
}

// ======== 播放控制（key 维度） ========

moe_audio_result moe_audio_play(const char* key, int32_t loop_count) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    moe_audio_result pre = check_key_registered(e, key);
    if (pre != MOE_AUDIO_OK) return pre;

    e->Play_ex(key, static_cast<int>(loop_count));
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_stop(const char* key) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    e->Stop(key);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_pause(const char* key) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    e->SetPaused(key, true);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_resume(const char* key) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    e->SetPaused(key, false);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fade_out(const char* key, int64_t duration_ms) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    if (!e->fade_out(key, static_cast<int>(duration_ms))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

// ======== 播放控制（通道维度） ========

moe_audio_result moe_audio_play_on_channel(const char* key, int32_t channel,
                                            int32_t loop_count) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    if (!valid_channel(channel)) {
        set_error("通道越界: %d", channel);
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    moe_audio_result pre = check_key_registered(e, key);
    if (pre != MOE_AUDIO_OK) return pre;

    e->Play_ex(key, channel, static_cast<int>(loop_count));
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_stop_channel(int32_t channel) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel)) {
        set_error("通道越界: %d", channel);
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    e->StopChannel(channel);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_pause_channel(int32_t channel) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel)) {
        set_error("通道越界: %d", channel);
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    e->SetChannelPaused(channel, true);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_resume_channel(int32_t channel) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel)) {
        set_error("通道越界: %d", channel);
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    e->SetChannelPaused(channel, false);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_clear_channel(int32_t channel) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel)) {
        set_error("通道越界: %d", channel);
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    e->clear_channel(channel);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fade_out_channel(int32_t channel, int64_t duration_ms) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel)) {
        set_error("通道越界: %d", channel);
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    if (!e->fade_out_channel(channel, static_cast<int>(duration_ms))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_seek(const char* key, int64_t ms) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    moe_audio_result pre = check_key_registered(e, key);
    if (pre != MOE_AUDIO_OK) return pre;

    MOE_AudioState st = e->get_state(key);
    if (st != MOE_AudioState::Playing && st != MOE_AudioState::Paused) {
        set_error("键不在播放/暂停状态，无法 seek: %s", key);
        return MOE_AUDIO_ERR_NOT_PLAYING;
    }

    e->seek(key, ms);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_seek_channel(int32_t channel, int64_t ms) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel)) {
        set_error("通道越界: %d", channel);
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }

    MOE_AudioState st = e->get_channel_state(channel);
    if (st != MOE_AudioState::Playing && st != MOE_AudioState::Paused) {
        set_error("通道不在播放/暂停状态，无法 seek: %d", channel);
        return MOE_AUDIO_ERR_NOT_PLAYING;
    }

    e->seek_channel(channel, ms);
    return MOE_AUDIO_OK;
}

// ======== 参数与查询（key 维度） ========

moe_audio_result moe_audio_set_volume(const char* key, float volume) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    e->set_volume(key, volume);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_get_volume(const char* key, float* out) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key) || !out) {
        set_error("key 或 out 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    moe_audio_result pre = check_key_registered(e, key);
    if (pre != MOE_AUDIO_OK) return pre;

    *out = e->get_volume(key);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_set_loop(const char* key, int32_t loop_count) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    e->set_loop_count(key, loop_count);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_get_loop(const char* key, int32_t* out) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key) || !out) {
        set_error("key 或 out 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    moe_audio_result pre = check_key_registered(e, key);
    if (pre != MOE_AUDIO_OK) return pre;

    *out = e->get_loop_count(key);
    return MOE_AUDIO_OK;
}

MOE_AUDIO_STATE moe_audio_get_state(const char* key) {
    if (!valid_key(key)) return MOE_AUDIO_STATE_NOT_LOADED;
    if (!g_initialized.load()) return MOE_AUDIO_STATE_NOT_LOADED;
    return static_cast<MOE_AUDIO_STATE>(MoeAudio::GetEngine()->get_state(key));
}

bool moe_audio_is_playing(const char* key) {
    if (!valid_key(key)) return false;
    if (!g_initialized.load()) return false;
    return MoeAudio::GetEngine()->is_playing(key);
}

moe_audio_result moe_audio_get_time_ms(const char* key, int64_t* out_ms) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key) || !out_ms) {
        set_error("key 或 out 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    moe_audio_result pre = check_key_registered(e, key);
    if (pre != MOE_AUDIO_OK) return pre;

    *out_ms = static_cast<int64_t>(e->get_time_ms(key));
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_get_duration_ms(const char* key, int64_t* out_ms) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key) || !out_ms) {
        set_error("key 或 out 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    moe_audio_result pre = check_key_registered(e, key);
    if (pre != MOE_AUDIO_OK) return pre;

    *out_ms = static_cast<int64_t>(e->get_duration_ms(key));
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_get_position(const char* key, uint64_t* out_frames) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key) || !out_frames) {
        set_error("key 或 out 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    moe_audio_result pre = check_key_registered(e, key);
    if (pre != MOE_AUDIO_OK) return pre;

    *out_frames = e->get_position(key);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_get_position_ms(const char* key, int64_t* out_ms) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key) || !out_ms) {
        set_error("key 或 out 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    moe_audio_result pre = check_key_registered(e, key);
    if (pre != MOE_AUDIO_OK) return pre;

    *out_ms = e->get_position_ms(key);
    return MOE_AUDIO_OK;
}

// ======== 参数与查询（通道维度） ========

moe_audio_result moe_audio_set_channel_volume(int32_t channel, float volume) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel)) {
        set_error("通道越界: %d", channel);
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    e->set_channel_volume(channel, volume);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_get_channel_volume(int32_t channel, float* out) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel) || !out) {
        set_error("通道越界或 out 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    *out = e->get_channel_volume(channel);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_get_channel_loop(int32_t channel, int32_t* out) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel) || !out) {
        set_error("通道越界或 out 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    *out = e->get_channel_loop_count(channel);
    return MOE_AUDIO_OK;
}

MOE_AUDIO_STATE moe_audio_get_channel_state(int32_t channel) {
    if (!valid_channel(channel)) return MOE_AUDIO_STATE_NOT_LOADED;
    if (!g_initialized.load()) return MOE_AUDIO_STATE_NOT_LOADED;
    return static_cast<MOE_AUDIO_STATE>(MoeAudio::GetEngine()->get_channel_state(channel));
}

bool moe_audio_is_channel_playing(int32_t channel) {
    if (!valid_channel(channel)) return false;
    if (!g_initialized.load()) return false;
    return MoeAudio::GetEngine()->is_channel_playing(channel);
}

moe_audio_result moe_audio_get_channel_position(int32_t channel, uint64_t* out_frames) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel) || !out_frames) {
        set_error("通道越界或 out 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    *out_frames = e->get_channel_position(channel);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_get_channel_position_ms(int32_t channel, int64_t* out_ms) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel) || !out_ms) {
        set_error("通道越界或 out 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    *out_ms = e->get_channel_position_ms(channel);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_get_channel_time_ms(int32_t channel, int64_t* out_ms) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel) || !out_ms) {
        set_error("通道越界或 out 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    *out_ms = static_cast<int64_t>(e->get_channel_time_ms(channel));
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_get_channel_duration_ms(int32_t channel, int64_t* out_ms) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel) || !out_ms) {
        set_error("通道越界或 out 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    *out_ms = static_cast<int64_t>(e->get_channel_duration_ms(channel));
    return MOE_AUDIO_OK;
}

// ======== 设备信息 ========

moe_audio_result moe_audio_get_sample_rate(int32_t* out_hz) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!out_hz) {
        set_error("out 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    *out_hz = e->get_sample_rate();
    return MOE_AUDIO_OK;
}

// ======== 键与通道映射 ========

moe_audio_result moe_audio_get_channel_of(const char* key, int32_t* out_channel) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key) || !out_channel) {
        set_error("key 或 out 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    *out_channel = e->get_channel(key);
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_get_key_of_channel(int32_t channel, char* buf, size_t buf_size) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel) || !buf || buf_size == 0) {
        set_error("通道越界或缓冲区无效");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    AudioKey k = e->get_key(channel);
    snprintf(buf, buf_size, "%s", k.c_str());
    return MOE_AUDIO_OK;
}

// ======== 音效（key 维度） ========

moe_audio_result moe_audio_fx_add_echo(const char* key, float delay_ms, float decay) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    moe_audio_result pre = check_key_playing(e, key);
    if (pre != MOE_AUDIO_OK) return pre;

    if (!e->add_effect(key, std::make_unique<EchoEffect>(delay_ms, decay))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_add_reverb(const char* key, float room_size, float damping,
                                         float wet, float dry) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    moe_audio_result pre = check_key_playing(e, key);
    if (pre != MOE_AUDIO_OK) return pre;

    if (!e->add_effect(key, std::make_unique<ReverbEffect>(room_size, damping, wet, dry))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_add_lowpass(const char* key, float cutoff_hz) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    moe_audio_result pre = check_key_playing(e, key);
    if (pre != MOE_AUDIO_OK) return pre;

    if (!e->add_effect(key, std::make_unique<LowpassEffect>(cutoff_hz))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_add_highpass(const char* key, float cutoff_hz) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    moe_audio_result pre = check_key_playing(e, key);
    if (pre != MOE_AUDIO_OK) return pre;

    if (!e->add_effect(key, std::make_unique<HighpassEffect>(cutoff_hz))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_add_fade_in(const char* key, int64_t duration_ms,
                                          float start_vol, float target_vol) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    moe_audio_result pre = check_key_playing(e, key);
    if (pre != MOE_AUDIO_OK) return pre;

    if (!e->add_effect(key, std::make_unique<FadeInEffect>(
            static_cast<int>(duration_ms), start_vol, target_vol))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_clear(const char* key) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    e->clear_effects(key);
    return MOE_AUDIO_OK;
}

// ======== 音效（全局混音后） ========

moe_audio_result moe_audio_fx_global_add_echo(float delay_ms, float decay) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!e->add_global_effect(std::make_unique<EchoEffect>(delay_ms, decay))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_global_add_reverb(float room_size, float damping,
                                                float wet, float dry) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!e->add_global_effect(std::make_unique<ReverbEffect>(room_size, damping, wet, dry))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_global_add_lowpass(float cutoff_hz) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!e->add_global_effect(std::make_unique<LowpassEffect>(cutoff_hz))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_global_add_highpass(float cutoff_hz) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!e->add_global_effect(std::make_unique<HighpassEffect>(cutoff_hz))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_global_add_fade_in(int64_t duration_ms,
                                                 float start_vol, float target_vol) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!e->add_global_effect(std::make_unique<FadeInEffect>(
            static_cast<int>(duration_ms), start_vol, target_vol))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_global_clear(void) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    e->clear_global_effects();
    return MOE_AUDIO_OK;
}

// ======== 音效（通道维度；通道未播放时音效保留，下次播放生效） ========

moe_audio_result moe_audio_fx_add_echo_to_channel(int32_t channel, float delay_ms, float decay) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel)) {
        set_error("通道越界: %d", channel);
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    if (!e->add_effect_to_channel(channel, std::make_unique<EchoEffect>(delay_ms, decay))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_add_reverb_to_channel(int32_t channel, float room_size,
                                                    float damping, float wet, float dry) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel)) {
        set_error("通道越界: %d", channel);
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    if (!e->add_effect_to_channel(channel,
        std::make_unique<ReverbEffect>(room_size, damping, wet, dry))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_add_lowpass_to_channel(int32_t channel, float cutoff_hz) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel)) {
        set_error("通道越界: %d", channel);
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    if (!e->add_effect_to_channel(channel, std::make_unique<LowpassEffect>(cutoff_hz))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_add_highpass_to_channel(int32_t channel, float cutoff_hz) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel)) {
        set_error("通道越界: %d", channel);
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    if (!e->add_effect_to_channel(channel, std::make_unique<HighpassEffect>(cutoff_hz))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_add_fade_in_to_channel(int32_t channel, int64_t duration_ms,
                                                     float start_vol, float target_vol) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel)) {
        set_error("通道越界: %d", channel);
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    if (!e->add_effect_to_channel(channel, std::make_unique<FadeInEffect>(
            static_cast<int>(duration_ms), start_vol, target_vol))) {
        set_error("音效操作队列已满");
        return MOE_AUDIO_ERR_FX_QUEUE_FULL;
    }
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_fx_clear_channel(int32_t channel) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_channel(channel)) {
        set_error("通道越界: %d", channel);
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    e->clear_channel_effects(channel);
    return MOE_AUDIO_OK;
}

// ======== 自定义 DSP ========

moe_audio_result moe_audio_set_postmix_handler(moe_audio_postmix_fn fn, void* user_data) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;

    if (!fn) {
        e->clear_postmix_callback();
        return MOE_AUDIO_OK;
    }
    e->set_postmix_callback([fn, user_data](float* buffer, int frames,
                                             int channels, int sample_rate) {
        fn(buffer, frames, channels, sample_rate, user_data);
    });
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_clear_postmix_handler(void) {
    AudioEngine* e = eng_or_error();
    if (!e) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    e->clear_postmix_callback();
    return MOE_AUDIO_OK;
}

// ======== 同步回调 ========

moe_audio_result moe_audio_add_sync_callback(const char* key, int64_t ms,
                                              moe_audio_callback fn, void* user_data) {
    AudioDataManager* mgr = mgr_or_error();
    if (!mgr) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key) || !fn) {
        set_error("key 或回调为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    mgr->add_sync_callback(key, static_cast<int>(ms),
        [fn, user_data]() { fn(user_data); });
    return MOE_AUDIO_OK;
}

moe_audio_result moe_audio_clear_sync_callbacks(const char* key) {
    AudioDataManager* mgr = mgr_or_error();
    if (!mgr) return MOE_AUDIO_ERR_NOT_INITIALIZED;
    if (!valid_key(key)) {
        set_error("key 为空");
        return MOE_AUDIO_ERR_INVALID_ARGUMENT;
    }
    mgr->clear_sync_callbacks(key);
    return MOE_AUDIO_OK;
}

// ======== 错误与版本 ========

const char* moe_audio_get_last_error(void) {
    return g_last_error.c_str();  // thread_local std::string，永不悬空
}

int moe_audio_get_version(void) {
    return (MOE_AUDIO_VERSION_MAJOR << 16)
         | (MOE_AUDIO_VERSION_MINOR << 8)
         | MOE_AUDIO_VERSION_PATCH;
}

} // extern "C"

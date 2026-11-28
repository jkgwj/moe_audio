// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "engine/audio_engine.h"
#include "engine/audio_command.h"
#include "LL_MOE_LOG.h"
#include "resource/audio_data_manager.h"
#include "data/playback_source.h"
#include "data/playback/pcm_playback_source.h"
#include "data/stream_audio_data.h"
#include "data/playback/stream_playback_source.h"
#include "engine/effects/fade_out_effect.h"
#include <algorithm>
#include <chrono>
#include <cstring>

AudioEngine* AudioEngine::Instance() {
    static AudioEngine instance;  // C++11 保证线程安全
    return &instance;
}

AudioEngine::AudioEngine() {
    LL_MOE_CORE_INFO("AudioEngine: 正在初始化");

    for (auto& channel : channels_) {
        channel.clear();
        channel.stream = nullptr;
    }
    for (auto& stream : streams_) {
        stream = nullptr;
    }

    if (!Start()) {
        LL_MOE_CORE_ERROR("AudioEngine: 音频设备初始化失败");
    }
}

AudioEngine::~AudioEngine() {
    Free();
}

// ======== 依赖注入 ========

void AudioEngine::set_data_manager(AudioDataManager* manager) {
    data_manager_ = manager;
    LL_MOE_CORE_INFO("AudioEngine: 数据管理器已注入");
}

// ======== 播放控制 ========

void AudioEngine::Play(AudioKey key, int channel) {
    Play_ex(key, channel, 1);
}

void AudioEngine::Play(AudioKey key) {
    Play_ex(key, 1);
}

void AudioEngine::Play_ex(AudioKey key, int loop_count) {
    Command cmd{ CommandType::PLAY, key, -1, loop_count, 0.0f, 0 };
    submit_command(cmd);
}

void AudioEngine::Play_ex(AudioKey key, int channel, int loop_count) {
    if (channel < 0 || channel >= MAX_CHANNELS) {
        LL_MOE_CORE_ERROR("AudioEngine::Play_ex: 无效的通道号 {}", channel);
        return;
    }
    if (IsReloading()) {
        LL_MOE_CORE_WARN("AudioEngine::Play_ex: 资源重载期间拒绝播放");
        return;
    }

    // 锁外懒加载：get_audio_data 永不在持 setup_mutex 时调用（锁层级）
    std::shared_ptr<AudioBase> audio_data = get_audio_data(key);
    if (!audio_data || !audio_data->is_valid()) {
        LL_MOE_CORE_ERROR("AudioEngine::Play_ex: 无效的音频数据");
        return;
    }

    AudioChannel& ch = channels_[channel];

    // 锁外确定播放源（重 I/O 不持通道锁；失败时通道现状不受影响）
    // 流式：clone + open → StreamPlaybackSource（填充线程 + 环形缓冲）；
    // PCM：PcmPlaybackSource（共享资产 + 帧索引，直读）
    std::shared_ptr<IPlaybackSource> new_source;
    const int device_rate = device_freq_.load();
    if (auto* stream_src = dynamic_cast<StreamAudioData*>(audio_data.get())) {
        auto new_stream = stream_src->clone();
        if (!new_stream || !new_stream->open(device_rate)) {
            LL_MOE_CORE_ERROR("AudioEngine::Play_ex: 打开流数据失败");
            return;
        }
        new_source = std::make_shared<StreamPlaybackSource>(std::move(new_stream), loop_count);
    }
    else {
        new_source = std::make_shared<PcmPlaybackSource>(
            std::dynamic_pointer_cast<PCMAudioData>(audio_data), loop_count);
    }

    // 通道冲突处理: 指定通道已有音频在播放/暂停
    // 1) 先设状态 → 2) update_stream_bindings (阻塞到音频线程安全) → 3) 改数据
    // 两段式：第一段抢占解绑、第二段替换播放源；两段之间释放锁，并发 Play 以最后完成第二段者为准
    {
        std::lock_guard<std::mutex> lock(ch.setup_mutex);
        if (ch.is_active.load()) {
            ch.state.store(MOE_AudioState::Paused);
            ch.is_active.store(false);
            ch.fade_out_done.store(false);
            execute_pending_callbacks(channel);
            update_stream_bindings();  // SDL 设备锁保证此时没有正在执行的音频回调
        }

        // 清理已完成的效果 (如上次的 FadeOutEffect)，保留用户新添加的 (如 FadeInEffect)
        // compact 经操作队列提交，下个缓冲边界应用——遍历早已跳过完成音效，延迟无害
        ch.pre_effects.compact(IsAudioThread());
        ch.pre_effects.reset();
    }

    // 重载窗口可能在取资源期间打开：此时放弃挂载，避免把旧代资源接到通道上
    if (IsReloading()) {
        LL_MOE_CORE_WARN("AudioEngine::Play_ex: 资源重载期间放弃挂载");
        return;
    }

    // 第二段：替换播放源（数据字段先写、状态原子量最后写——音频线程读侧协议）
    {
        std::lock_guard<std::mutex> lock(ch.setup_mutex);

        // 与重置/拆除在同一把锁下复核：若重置正在等待本锁，挂载会在其清扫时被移除；
        // 若重置已先完成，则这里直接放弃，避免接到已销毁的设备/流上
        if (IsReloading()) {
            LL_MOE_CORE_WARN("AudioEngine::Play_ex: 资源重载已开始，放弃挂载");
            return;
        }

        ch.audio_key = key;

        // 播放源：流式 StreamPlaybackSource 或 PcmPlaybackSource（位置统一由源持有）
        ch.source_ = std::move(new_source);

        // 移动消耗同步回调队列 (从 AudioBase 取出，一次性消耗)
        std::queue<_AudioSyncfunc> new_sync_queue;
        std::vector<_AudioSyncfunc> new_pending;

        std::queue<_AudioSyncfunc> source_queue;
        std::swap(source_queue, audio_data->info.sync_func_queue);
        while (!source_queue.empty()) {
            auto sf = source_queue.front();
            source_queue.pop();
            if (sf.ms >= 0) {
                new_sync_queue.push(std::move(sf));
            }
            else {
                new_pending.push_back(std::move(sf));
            }
        }

        {
            std::lock_guard<std::mutex> lock(ch.queue_mutex);
            ch.sync_queue = std::move(new_sync_queue);
            ch.pending_callbacks = std::move(new_pending);
        }

        ch.read_position.store(0);
        ch.samples_played.store(0);
        ch.loop_count.store(loop_count);
        ch.pending_seek_gen_.store(0);
        ch.seek_hold_deadline_.store(0);
        ch.state.store(MOE_AudioState::Playing);
        ch.is_active.store(true);
        // 通道音量语义：Play 不重置音量，保持 set 后的值（默认 MoeAudioCfg::DEFAULT_VOLUME）
    }

    update_stream_bindings();
    ensure_audio_device_running();

    LL_MOE_CORE_DEBUG("AudioEngine::Play_ex: 通道 {} 正在播放，循环模式={}",
        channel, (loop_count == -1 ? "无限循环" : "固定次数"));
}

void AudioEngine::Stop(AudioKey key) {
    Command cmd{ CommandType::STOP, key, -1, 0, 0.0f, 0 };
    submit_command(cmd);
}

void AudioEngine::StopChannel(int channel) {
    if (channel < 0 || channel >= MAX_CHANNELS) return;
    AudioChannel& ch = channels_[channel];
    if (!ch.is_active.load()) return;

    {
        std::lock_guard<std::mutex> lock(ch.setup_mutex);
        ch.state.store(MOE_AudioState::Stoped);
        ch.is_active.store(false);
        ch.source_.reset();
        ch.pending_seek_gen_.store(0);
        ch.seek_hold_deadline_.store(0);
    }
    ch.read_position.store(0);
    ch.samples_played.store(0);
    execute_pending_callbacks(channel);
    update_stream_bindings();
    stop_audio_device_if_idle();
}

void AudioEngine::seek(AudioKey key, int64_t ms) {
    Command cmd{ CommandType::SEEK, std::move(key), -1, 0, 0.0f, 0 };
    cmd.seek_ms = ms;
    submit_command(cmd);
}

void AudioEngine::seek_channel(int channel, int64_t ms) {
    if (channel < 0 || channel >= MAX_CHANNELS) return;
    Command cmd{ CommandType::SEEK, AudioKey{}, channel, 0, 0.0f, 0 };
    cmd.seek_ms = ms;
    submit_command(cmd);
}

void AudioEngine::Paused(AudioKey key) {
    // 旧 toggle 语义：执行时按通道当前状态翻转
    Command cmd{ CommandType::PAUSE, key, -1, 0, 0.0f, -1 };
    submit_command(cmd);
}

void AudioEngine::SetPaused(AudioKey key, bool paused) {
    // 幂等语义：执行时已处于目标状态则不动作，连续提交不会状态反转
    Command cmd{ CommandType::PAUSE, key, -1, 0, 0.0f, paused ? 1 : 0 };
    submit_command(cmd);
}

void AudioEngine::PauseChannel(int channel) {
    if (channel < 0 || channel >= MAX_CHANNELS) return;
    AudioChannel& ch = channels_[channel];
    MOE_AudioState s = ch.state.load();

    if (s == MOE_AudioState::Playing) {
        ch.state.store(MOE_AudioState::Paused);
        update_stream_bindings();
        stop_audio_device_if_idle();
    }
    else if (s == MOE_AudioState::Paused) {
        ch.state.store(MOE_AudioState::Playing);
        update_stream_bindings();
        ensure_audio_device_running();
    }
}

void AudioEngine::SetChannelPaused(int channel, bool paused) {
    if (channel < 0 || channel >= MAX_CHANNELS) return;
    AudioChannel& ch = channels_[channel];
    MOE_AudioState s = ch.state.load();

    // 幂等：仅在当前状态与目标不一致时动作
    if (paused && s == MOE_AudioState::Playing) {
        ch.state.store(MOE_AudioState::Paused);
        update_stream_bindings();
        stop_audio_device_if_idle();
    }
    else if (!paused && s == MOE_AudioState::Paused) {
        ch.state.store(MOE_AudioState::Playing);
        update_stream_bindings();
        ensure_audio_device_running();
    }
}

void AudioEngine::clear_channel(int id) {
    if (id >= 0 && id < MAX_CHANNELS) {
        {
            std::lock_guard<std::mutex> lock(channels_[id].setup_mutex);
            channels_[id].clear();
        }
        update_stream_bindings();
        stop_audio_device_if_idle();
        LL_MOE_CORE_DEBUG("AudioEngine::clear_channel: 通道 {} 已清空", id);
    }
}

MOE_AudioState AudioEngine::get_state(AudioKey key) {
    // 单遍扫描: 同一 key 可能出现在多个通道上，取最活跃的状态
    // Playing > Paused > 其他；数据字段读取逐通道持 setup_mutex（短临界区，
    // 至多持一把），cache 检查在扫描锁全部释放之后（锁层级：不反向嵌套）
    bool has_paused = false;
    bool has_key = false;
    for (int i = 0; i < MAX_CHANNELS; ++i) {
        std::lock_guard<std::mutex> lock(channels_[i].setup_mutex);
        if (channels_[i].audio_key == key) {
            has_key = true;
            MOE_AudioState s = channels_[i].state.load();
            if (s == MOE_AudioState::Playing) {
                return MOE_AudioState::Playing;
            }
            if (s == MOE_AudioState::Paused) {
                has_paused = true;
            }
        }
    }
    if (has_paused) return MOE_AudioState::Paused;
    // 有通道持有该 key 但非活跃状态 (Stoped/Completed/Error)
    if (has_key) return MOE_AudioState::Stoped;
    // 不在任何通道上，检查引擎缓存中是否存在
    {
        std::lock_guard<std::mutex> lock(cache_mutex_);
        if (audio_cache_.find(key) != audio_cache_.end()) {
            return MOE_AudioState::Stoped;
        }
    }
    return MOE_AudioState::NotLoaded;
}

MOE_AudioState AudioEngine::get_channel_state(int channel) {
    if (channel < 0 || channel >= MAX_CHANNELS) return MOE_AudioState::Stoped;
    return channels_[channel].state.load();
}

void AudioEngine::set_volume(AudioKey key, float dst) {
    Command cmd{ CommandType::SET_VOLUME, key, -1, 0, dst, 0 };
    submit_command(cmd);
}

void AudioEngine::set_channel_volume(int channel, float dst) {
    if (channel < 0 || channel >= MAX_CHANNELS) return;
    float clamped = std::clamp(dst, 0.0f, 1.0f);
    AudioChannel& ch = channels_[channel];
    ch.volume.store(clamped);
    if (ch.stream) {
        SDL_SetAudioStreamGain(ch.stream, clamped);
    }
}

float AudioEngine::get_volume(AudioKey key) {
    int channel = find_channel_by_key(key);
    if (channel != -1) return channels_[channel].volume.load();
    return 0.0f;
}

float AudioEngine::get_channel_volume(int channel) {
    if (channel < 0 || channel >= MAX_CHANNELS) return 0.0f;
    return channels_[channel].volume.load();
}

void AudioEngine::set_loop_count(AudioKey key, int loop_count) {
    Command cmd{ CommandType::SET_LOOP, key, -1, loop_count, 0.0f, 0 };
    submit_command(cmd);
}

std::shared_ptr<AudioBase> AudioEngine::get_data(AudioKey key) {
    return get_audio_data(key);
}

int AudioEngine::get_channel(AudioKey key) {
    return find_channel_by_key(key);
}

AudioKey AudioEngine::get_key(int channel) {
    if (channel < 0 || channel >= MAX_CHANNELS)
#if USE_STRING_AUDIO_KEY
        return AudioKey{};
#else
        return -1;
#endif
    std::lock_guard<std::mutex> lock(channels_[channel].setup_mutex);
    return channels_[channel].audio_key;
}

uint64_t AudioEngine::get_position(AudioKey key) {
    int channel = find_channel_by_key(key);
    return get_channel_position(channel);
}

uint64_t AudioEngine::get_channel_position(int channel) {
    if (channel < 0 || channel >= MAX_CHANNELS) return 0;
    return channels_[channel].read_position.load();
}

int64_t AudioEngine::get_position_ms(AudioKey key) {
    return get_channel_position_ms(find_channel_by_key(key));
}

int64_t AudioEngine::get_channel_position_ms(int channel) {
    if (channel < 0 || channel >= MAX_CHANNELS) return 0;
    uint64_t frames = channels_[channel].read_position.load();  // 原子快照
    double per_frame_ms = time_per_frame_ms_.load();            // 设备未就绪时为 0
    if (per_frame_ms <= 0.0) return 0;
    return static_cast<int64_t>(frames * per_frame_ms);
}

int AudioEngine::get_time_ms(AudioKey key) {
    int channel = find_channel_by_key(key);
    return get_channel_time_ms(channel);
}

int AudioEngine::get_channel_time_ms(int channel) {
    if (channel < 0 || channel >= MAX_CHANNELS) return 0;
    uint64_t samples = channels_[channel].samples_played.load();
    return static_cast<int>(samples * time_per_frame_ms_.load());
}

int AudioEngine::get_duration_ms(AudioKey key) {
    std::shared_ptr<AudioBase> data = get_audio_data(key);
    return data ? data->get_duration_ms() : 0;
}

int AudioEngine::get_channel_duration_ms(int channel) {
    if (channel < 0 || channel >= MAX_CHANNELS) return 0;
    AudioChannel& ch = channels_[channel];
    std::lock_guard<std::mutex> lock(ch.setup_mutex);
    IPlaybackSource* source = ch.get_source();
    return source ? source->get_duration_ms() : 0;
}

bool AudioEngine::is_playing(AudioKey key) {
    return get_state(key) == MOE_AudioState::Playing;
}

bool AudioEngine::is_channel_playing(int channel) {
    return get_channel_state(channel) == MOE_AudioState::Playing;
}

int AudioEngine::get_loop_count(AudioKey key) {
    int channel = find_channel_by_key(key);
    return get_channel_loop_count(channel);
}

int AudioEngine::get_channel_loop_count(int channel) {
    if (channel < 0 || channel >= MAX_CHANNELS) return 0;
    return channels_[channel].loop_count.load();
}

void AudioEngine::Free() {
    if (IsAudioThread() || IsCommandThread()) {
        LL_MOE_CORE_WARN("AudioEngine::Free: 音频线程/命令线程内禁止调用");
        return;
    }

    LL_MOE_CORE_INFO("AudioEngine::Free: 正在释放资源");

    std::lock_guard<std::mutex> ctrl(control_mutex_);
    // 与热更新共用重载窗口：并发的 Play_ex 不会把资源挂到正在销毁的通道上
    ScopedReload reload_scope(*this);
    teardown_runtime(true);

    // 管理器指针已随模块释放流程失效，置空防止 Free 后误用
    data_manager_ = nullptr;

    LL_MOE_CORE_INFO("AudioEngine::Free: 资源释放完成");
}

// ======== 生命周期原语 ========

bool AudioEngine::Start() {
    std::lock_guard<std::mutex> ctrl(control_mutex_);
    return start_locked();
}

bool AudioEngine::start_locked() {
    if (is_running_.load() && audio_device_ != 0) {
        return true;
    }

    // 线程在但设备不在：先停线程，保证后续复位无并发。
    // 即使运行标志已落（上一次拆除中途失败），也要回收可能 joinable 的线程
    if (is_running_.load()) {
        is_running_.store(false);
        command_cv_.notify_all();
    }
    if (command_thread_.joinable()) {
        command_thread_.join();
    }
    abort_pending_commands();

    // 启动前完整复位上一次失败/关闭的残留
    release_audio_objects();
    active_streams_.clear();
    {
        std::lock_guard<std::mutex> lock(command_mutex_);
        while (!command_queue_.empty()) command_queue_.pop();
    }
    operations_count_.store(0);
    temp_buffer_.clear();
    device_suspended_.store(false);
    audio_device_playing_.store(false);
    audio_thread_id_.store(0);
    command_thread_id_.store(0);

    // 先开设备：失败时不存在使用空设备 ID 的命令线程
    if (!initialize_audio()) {
        return false;
    }

    is_running_.store(true);
    try {
        command_thread_ = std::thread(&AudioEngine::command_processor, this);
    }
    catch (...) {
        // 线程创建失败：回到完全停止状态，避免“运行标志为真但无命令线程”
        is_running_.store(false);
        release_audio_objects();
        LL_MOE_CORE_ERROR("AudioEngine::start_locked: 命令线程创建失败");
        return false;
    }
    LL_MOE_CORE_INFO("AudioEngine: 启动完成");
    return true;
}

bool AudioEngine::IsCommandThread() const {
    SDL_ThreadID id = command_thread_id_.load();
    return id != 0 && id == SDL_GetCurrentThreadID();
}

AudioEngine::ScopedReload::ScopedReload(AudioEngine& engine) : engine_(engine) {
    engine_.reload_depth_.fetch_add(1);
}

AudioEngine::ScopedReload::~ScopedReload() {
    engine_.reload_depth_.fetch_sub(1);
}

void AudioEngine::release_audio_objects() {
    // 与绑定表更新串行：防止在途 update_stream_bindings 与销毁流交叉
    std::lock_guard<std::mutex> bind(binding_mutex_);

    // 先解绑全部流，再销毁流与设备；空指针/空设备幂等
    if (audio_device_ != 0) {
        SDL_BindAudioStreams(audio_device_, nullptr, 0);
    }
    for (int i = 0; i < MAX_CHANNELS; ++i) {
        if (streams_[i]) {
            SDL_DestroyAudioStream(streams_[i]);
            streams_[i] = nullptr;
        }
        channels_[i].stream = nullptr;
        channels_[i].stream_bound = false;
    }
    if (audio_device_ != 0) {
        // 生命周期节点：设备关闭前的最后一次 Pause，不经过 refresh_device_state
        SDL_PauseAudioDevice(audio_device_);
        SDL_CloseAudioDevice(audio_device_);
        audio_device_ = 0;
    }
    SDL_zero(device_spec_);
    device_freq_.store(0);
    time_per_frame_ms_.store(0.0);
    active_streams_.clear();
    audio_device_playing_.store(false);
    audio_thread_id_.store(0);
}

void AudioEngine::ClearAudioCache() {
    // 先推进代际、再清表：早于本点开始的懒加载在写回时必然看到代际变化而放弃，
    // 不会在清表之后把旧对象回填
    cache_generation_.fetch_add(1);

    std::unordered_map<AudioKey, std::shared_ptr<AudioBase>> cleared;
    {
        std::lock_guard<std::mutex> lock(cache_mutex_);
        cleared.swap(audio_cache_);
    }
    cleared.clear();
}

bool AudioEngine::Reset() {
    if (IsAudioThread() || IsCommandThread()) {
        LL_MOE_CORE_WARN("AudioEngine::Reset: 音频线程/命令线程内禁止调用");
        return false;
    }

    std::lock_guard<std::mutex> ctrl(control_mutex_);
    if (!is_running_.load()) {
        LL_MOE_CORE_WARN("AudioEngine::Reset: 引擎未运行");
        return false;
    }

    ScopedReload reload_scope(*this);

    auto completion = std::make_shared<CommandCompletion>();
    {
        std::lock_guard<std::mutex> lock(command_mutex_);
        // 热更新使排队中的播放指令全部失效：丢弃并释放等待方
        while (!command_queue_.empty()) {
            Command dropped = std::move(command_queue_.front());
            command_queue_.pop();
            abandon_command_locked(dropped);
        }
        Command cmd{};
        cmd.type = CommandType::RESET;
        cmd.channel = -1;
        cmd.completion = completion;
        command_queue_.push(std::move(cmd));
        command_cv_.notify_all();
    }

    std::unique_lock<std::mutex> lock(completion->mutex);
    completion->cv.wait(lock, [&completion]() { return completion->done; });
    return completion->ok;
}

bool AudioEngine::Restart() {
    if (IsAudioThread() || IsCommandThread()) {
        LL_MOE_CORE_WARN("AudioEngine::Restart: 音频线程/命令线程内禁止调用");
        return false;
    }

    std::lock_guard<std::mutex> ctrl(control_mutex_);
    ScopedReload reload_scope(*this);

    // 已完全停止：直接启动（Start 内部会完整复位）
    if (!is_running_.load() && audio_device_ == 0) {
        return start_locked();
    }

    is_running_.store(false);
    command_cv_.notify_all();
    if (command_thread_.joinable()) {
        command_thread_.join();
    }
    abort_pending_commands();

    teardown_runtime(false);
    return start_locked();
}

void AudioEngine::reset_runtime_state() {
    {
        // 冻结全部通道写者：状态先落、解绑等设备锁，再动播放源。
        // 32 个 setup_mutex 不会与其它多锁持有者交叉（其它路径至多持一把）
        std::array<std::unique_lock<std::mutex>, MAX_CHANNELS> locks;
        for (int i = 0; i < MAX_CHANNELS; ++i) {
            locks[i] = std::unique_lock<std::mutex>(channels_[i].setup_mutex);
            channels_[i].state.store(MOE_AudioState::Stoped);
            channels_[i].is_active.store(false);
            channels_[i].pending_seek_gen_.store(0);
            channels_[i].seek_hold_deadline_.store(0);
            channels_[i].fade_out_done.store(false);
        }
        update_stream_bindings();

        for (int i = 0; i < MAX_CHANNELS; ++i) {
            channels_[i].clear();
            if (channels_[i].stream) {
                // channel.clear() 只复位原子音量，SDL 增益需要显式同步
                SDL_SetAudioStreamGain(channels_[i].stream, MoeAudioCfg::DEFAULT_VOLUME);
            }
            // 设备仍在运行，不 destroy_all：经操作环移除，在下个回调边界生效
            channels_[i].pre_effects.clear(false);
        }
    }

    global_effects_.clear(false);
    {
        std::lock_guard<std::mutex> lock(postmix_mutex_);
        postmix_callback_ = nullptr;
    }

    ClearAudioCache();
    operations_count_.store(0);

    // 设备状态由唯一的 refresh 决策点收敛（无活跃通道即暂停）
    refresh_device_state();
}

void AudioEngine::teardown_runtime(bool join_thread) {
    if (join_thread) {
        is_running_.store(false);
        command_cv_.notify_all();
        if (command_thread_.joinable()) {
            command_thread_.join();
        }
    }
    abort_pending_commands();

    {
        // 冻结全部通道写者，保住“状态→解绑→清源”的顺序
        std::array<std::unique_lock<std::mutex>, MAX_CHANNELS> locks;
        for (int i = 0; i < MAX_CHANNELS; ++i) {
            locks[i] = std::unique_lock<std::mutex>(channels_[i].setup_mutex);
            channels_[i].state.store(MOE_AudioState::Stoped);
            channels_[i].is_active.store(false);
            channels_[i].pending_seek_gen_.store(0);
            channels_[i].seek_hold_deadline_.store(0);
            channels_[i].fade_out_done.store(false);
        }
        update_stream_bindings();   // 解绑；等设备锁，确保无在途音频回调

        for (int i = 0; i < MAX_CHANNELS; ++i) {
            channels_[i].clear();
        }
        // 持锁销毁流与设备，避免窗口内被同步通道接口重新挂载
        release_audio_objects();
    }

    // 设备已关、命令线程已停：可安全析构全部音效对象
    for (auto& channel : channels_) {
        channel.pre_effects.destroy_all();
    }
    global_effects_.destroy_all();
    {
        std::lock_guard<std::mutex> lock(postmix_mutex_);
        postmix_callback_ = nullptr;
    }

    ClearAudioCache();
    {
        std::lock_guard<std::mutex> lock(command_mutex_);
        while (!command_queue_.empty()) command_queue_.pop();
    }
    active_streams_.clear();
    operations_count_.store(0);
    temp_buffer_.clear();
    temp_buffer_.shrink_to_fit();

    // 单例不销毁：复位全部标志，防止再次 Start 带入残留状态
    device_suspended_.store(false);
    audio_device_playing_.store(false);
    audio_thread_id_.store(0);
    command_thread_id_.store(0);
}

void AudioEngine::abort_pending_commands() {
    std::lock_guard<std::mutex> lock(command_mutex_);
    while (!command_queue_.empty()) {
        Command cmd = std::move(command_queue_.front());
        command_queue_.pop();
        abandon_command_locked(cmd);
    }
}

void AudioEngine::abandon_command_locked(Command& cmd) {
    if (!cmd.completion) return;
    {
        std::lock_guard<std::mutex> lock(cmd.completion->mutex);
        cmd.completion->done = true;
        cmd.completion->ok = false;
    }
    cmd.completion->cv.notify_all();
}

// ======== 音效 ========

bool AudioEngine::add_effect(AudioKey key,
    std::unique_ptr<AudioEffect> effect) {
    if (!effect) {
        LL_MOE_CORE_WARN("AudioEngine::add_effect: effect 为空");
        return false;
    }
    int channel = find_channel_by_key(key);
    if (channel == -1) {
        LL_MOE_CORE_WARN("AudioEngine::add_effect: key={} 未在播放，效果未添加", key);
        return false;
    }
    std::shared_ptr<AudioEffect> fx = std::move(effect);
    if (!channels_[channel].pre_effects.add_effect(std::move(fx), IsAudioThread())) {
        LL_MOE_CORE_ERROR("AudioEngine::add_effect: 音效操作队列已满，key={}", key);
        return false;
    }
    return true;
}

void AudioEngine::clear_effects(AudioKey key) {
    int channel = find_channel_by_key(key);
    if (channel == -1) {
        LL_MOE_CORE_WARN("AudioEngine::clear_effects: key={} 未在播放", key);
        return;
    }
    channels_[channel].pre_effects.clear(IsAudioThread());
}

bool AudioEngine::add_effect_to_channel(int channel,
    std::unique_ptr<AudioEffect> effect) {
    if (channel < 0 || channel >= MAX_CHANNELS) {
        LL_MOE_CORE_WARN("AudioEngine::add_effect_to_channel: channel={} 越界", channel);
        return false;
    }
    if (!effect) {
        LL_MOE_CORE_WARN("AudioEngine::add_effect_to_channel: effect 为空");
        return false;
    }
    std::shared_ptr<AudioEffect> fx = std::move(effect);
    if (!channels_[channel].pre_effects.add_effect(std::move(fx), IsAudioThread())) {
        LL_MOE_CORE_ERROR("AudioEngine::add_effect_to_channel: 音效操作队列已满");
        return false;
    }
    return true;
}

void AudioEngine::clear_channel_effects(int channel) {
    if (channel < 0 || channel >= MAX_CHANNELS) {
        LL_MOE_CORE_WARN("AudioEngine::clear_channel_effects: channel={} 越界", channel);
        return;
    }
    channels_[channel].pre_effects.clear(IsAudioThread());
}

bool AudioEngine::fade_out(AudioKey key, int duration_ms) {
    int channel = find_channel_by_key(key);
    if (channel == -1) {
        LL_MOE_CORE_WARN("AudioEngine::fade_out: key={} 未在播放", key);
        return false;
    }

    AudioChannel& ch = channels_[channel];
    if (ch.state.load() != MOE_AudioState::Playing) {
        LL_MOE_CORE_WARN("AudioEngine::fade_out: key={} 对应通道 {} 未在播放状态", key, channel);
        return false;
    }

    auto effect = std::make_shared<FadeOutEffect>(duration_ms, 1.0f, 0.0f);
    effect->set_done_callback([&ch]() {
        ch.fade_out_done.store(true);
        });
    if (!ch.pre_effects.add_effect(std::move(effect), IsAudioThread())) {
        LL_MOE_CORE_ERROR("AudioEngine::fade_out: 音效操作队列已满，key={}", key);
        return false;
    }

    LL_MOE_CORE_DEBUG("AudioEngine::fade_out: key={} 通道 {}，淡出时长 {}毫秒",
        key, channel, duration_ms);
    return true;
}

bool AudioEngine::fade_out_channel(int channel, int duration_ms) {
    if (channel < 0 || channel >= MAX_CHANNELS) {
        LL_MOE_CORE_WARN("AudioEngine::fade_out_channel: channel={} 越界", channel);
        return false;
    }

    AudioChannel& ch = channels_[channel];
    if (ch.state.load() != MOE_AudioState::Playing) {
        LL_MOE_CORE_WARN("AudioEngine::fade_out_channel: channel={} 未在播放状态", channel);
        return false;
    }

    auto effect = std::make_shared<FadeOutEffect>(duration_ms, 1.0f, 0.0f);
    effect->set_done_callback([&ch]() {
        ch.fade_out_done.store(true);
        });
    if (!ch.pre_effects.add_effect(std::move(effect), IsAudioThread())) {
        LL_MOE_CORE_ERROR("AudioEngine::fade_out_channel: 音效操作队列已满");
        return false;
    }

    LL_MOE_CORE_DEBUG("AudioEngine::fade_out_channel: channel={}，淡出时长 {}毫秒",
        channel, duration_ms);
    return true;
}

bool AudioEngine::add_global_effect(std::unique_ptr<AudioEffect> effect) {
    if (!effect) {
        return false;
    }
    std::shared_ptr<AudioEffect> fx = std::move(effect);
    if (!global_effects_.add_effect(std::move(fx), IsAudioThread())) {
        LL_MOE_CORE_ERROR("AudioEngine::add_global_effect: 音效操作队列已满");
        return false;
    }
    return true;
}

void AudioEngine::clear_global_effects() {
    global_effects_.clear(IsAudioThread());
}

// ======== 混音后回调（PostMix） ========

void AudioEngine::set_postmix_callback(PostMixCallback callback) {
    std::lock_guard<std::mutex> lock(postmix_mutex_);
    postmix_callback_ = std::move(callback);
}

void AudioEngine::clear_postmix_callback() {
    std::lock_guard<std::mutex> lock(postmix_mutex_);
    postmix_callback_ = nullptr;
}

// ======== 字符串命令 ========

#ifdef AUDIO_ENABLE_COMMAND
void AudioEngine::execute_command(const std::string& cmd,
    CommandCallback on_result) {
    AudioCommand::execute(this, cmd, std::move(on_result));
}
#endif

// ======== SDL 初始化（预创建 32 个音频流） ========

bool AudioEngine::initialize_audio() {
    if (!SDL_WasInit(SDL_INIT_AUDIO)) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            LL_MOE_CORE_ERROR("AudioEngine::init: SDL音频子系统初始化失败: {}",
                SDL_GetError());
            return false;
        }
    }

    SDL_AudioSpec desired_spec;
    SDL_zero(desired_spec);
    desired_spec.freq = MoeAudioCfg::DEFAULT_FREQUENCY;
    desired_spec.format = MoeAudioCfg::DEFAULT_FORMAT;
    desired_spec.channels = MoeAudioCfg::DEFAULT_CHANNELS;

    audio_device_ = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
        &desired_spec);
    if (audio_device_ == 0) {
        LL_MOE_CORE_ERROR("AudioEngine::init: 打开音频设备失败: {}",
            SDL_GetError());
        return false;
    }

    // 获取设备实际格式
    if (!SDL_GetAudioDeviceFormat(audio_device_, &device_spec_, nullptr)) {
        LL_MOE_CORE_ERROR("AudioEngine::init: 获取音频设备格式失败: {}",
            SDL_GetError());
        release_audio_objects();
        return false;
    }

    device_freq_.store(device_spec_.freq);
    time_per_frame_ms_.store(1000.0 / device_spec_.freq);

    // 预创建 32 个 SDL_AudioStream，全部指向设备输出格式
    for (int i = 0; i < MAX_CHANNELS; ++i) {
        streams_[i] = SDL_CreateAudioStream(nullptr, &device_spec_);
        if (!streams_[i]) {
            LL_MOE_CORE_ERROR("AudioEngine::init: 创建音频流 {} 失败: {}",
                i, SDL_GetError());
            // 统一走设备/流释放：已创建的流、通道指针与设备一并复位
            release_audio_objects();
            return false;
        }
        channels_[i].stream = streams_[i];
        // 音量统一由 SDL 流增益应用：初始同步为通道默认音量
        SDL_SetAudioStreamGain(streams_[i], channels_[i].volume.load());
        SDL_SetAudioStreamGetCallback(streams_[i], stream_callback, &channels_[i]);
    }

    // 设置 PostMix 回调
    SDL_SetAudioPostmixCallback(audio_device_, postmix_callback_wrapper, this);

    // 生命周期节点：设备创建后的初始 Pause，不经过 refresh_device_state
    //（此时尚无任何通道与线程，之后一切转换均由 refresh 决策）
    SDL_PauseAudioDevice(audio_device_);

    LL_MOE_CORE_INFO("AudioEngine::init: 音频设备已打开，采样率 {}Hz，{}声道，{}个音频流",
        device_spec_.freq, device_spec_.channels, MAX_CHANNELS);

    return true;
}

// ======== 流绑定管理 ========

void AudioEngine::update_stream_bindings() {
    std::lock_guard<std::mutex> lock(binding_mutex_);

    // 构建新的绑定列表（设备拆除期间 streams_ 可能为空，跳过）
    std::vector<SDL_AudioStream*> new_bindings;
    for (int i = 0; i < MAX_CHANNELS; ++i) {
        if (channels_[i].is_active.load() &&
            channels_[i].state.load() == MOE_AudioState::Playing &&
            streams_[i] != nullptr) {
            new_bindings.push_back(streams_[i]);
            channels_[i].stream_bound = true;
        }
        else {
            channels_[i].stream_bound = false;
        }
    }

    // 找出需要解绑的（旧绑定中不在新列表中的）
    std::vector<SDL_AudioStream*> to_unbind;
    for (auto* old_stream : active_streams_) {
        bool keep = false;
        for (auto* new_stream : new_bindings) {
            if (old_stream == new_stream) {
                keep = true;
                break;
            }
        }
        if (!keep) {
            to_unbind.push_back(old_stream);
        }
    }

    // 找出需要绑定的（新列表中不在旧绑定中的）
    std::vector<SDL_AudioStream*> to_bind;
    for (auto* new_stream : new_bindings) {
        bool already_bound = false;
        for (auto* old_stream : active_streams_) {
            if (new_stream == old_stream) {
                already_bound = true;
                break;
            }
        }
        if (!already_bound) {
            to_bind.push_back(new_stream);
        }
    }

    // 先解绑移除的流，再绑定新增的流
    if (!to_unbind.empty()) {
        SDL_UnbindAudioStreams(to_unbind.data(), static_cast<int>(to_unbind.size()));
    }
    if (!to_bind.empty()) {
        if (audio_device_ != 0) {
            SDL_BindAudioStreams(audio_device_, to_bind.data(), static_cast<int>(to_bind.size()));
        }
        else {
            LL_MOE_CORE_WARN("AudioEngine::update_stream_bindings: 设备未就绪，跳过绑定");
        }
    }

    active_streams_ = std::move(new_bindings);
}

void AudioEngine::ensure_audio_device_running() {
    refresh_device_state();
}

void AudioEngine::stop_audio_device_if_idle() {
    refresh_device_state();
}

bool AudioEngine::any_channel_playing() const {
    for (int i = 0; i < MAX_CHANNELS; ++i) {
        if (channels_[i].is_active.load() &&
            channels_[i].state.load() == MOE_AudioState::Playing) {
            return true;
        }
    }
    return false;
}

void AudioEngine::poll_pending_seek() {
    bool changed = false;
    for (int i = 0; i < MAX_CHANNELS; ++i) {
        AudioChannel& ch = channels_[i];
        if (ch.pending_seek_gen_.load(std::memory_order_relaxed) == 0) continue;  // 快路径：无挂起

        std::lock_guard<std::mutex> lock(ch.setup_mutex);
        if (ch.pending_seek_gen_.load(std::memory_order_relaxed) == 0) continue;  // 拿锁前可能被清

        IPlaybackSource* src = ch.get_source();
        if (!src || src->pending_generation() == 0) {
            // seek 已落地（或源已被清）：恢复 Playing
            ch.pending_seek_gen_.store(0, std::memory_order_relaxed);
            ch.seek_hold_deadline_.store(0, std::memory_order_relaxed);
            ch.state.store(MOE_AudioState::Playing);
            ch.is_active.store(true);
            changed = true;
        }
        else {
            // 未落地：检查最终超时（填充线程真卡死）
            int64_t deadline = ch.seek_hold_deadline_.load(std::memory_order_relaxed);
            if (deadline != 0) {
                int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count();
                if (now > deadline) {
                    LL_MOE_CORE_ERROR("AudioEngine: seek 落地兜底超时，通道 {} 转 Error", i);
                    ch.pending_seek_gen_.store(0, std::memory_order_relaxed);
                    ch.seek_hold_deadline_.store(0, std::memory_order_relaxed);
                    ch.state.store(MOE_AudioState::Error);
                    ch.is_active.store(false);
                    changed = true;
                }
            }
        }
    }
    if (changed) {
        update_stream_bindings();
    }
    // 设备运行状态由 command_processor 每轮 refresh_device_state() 收敛
}

void AudioEngine::refresh_device_state() {
    // 设备状态唯一决策点：本函数是 audio_device_playing_ 的唯一写点，
    // 也是全引擎唯一允许调用 SDL_Resume/PauseAudioDevice 的位置
    //（initialize_audio / Free 的设备开关节点除外，两处已注释标明）。
    // 音频回调线程禁止进入本函数（device_mutex_ 构成优先级反转入口）。
    std::lock_guard<std::mutex> lock(device_mutex_);

    // 设备拆除/启动失败期间：不向空设备下发状态转换
    if (audio_device_ == 0) {
        audio_device_playing_.store(false);
        return;
    }

    bool should_run = !device_suspended_.load() && any_channel_playing();

    if (should_run && !audio_device_playing_.load()) {
        SDL_ResumeAudioDevice(audio_device_);
        audio_device_playing_.store(true);
    }
    else if (!should_run && audio_device_playing_.load()) {
        SDL_PauseAudioDevice(audio_device_);
        audio_device_playing_.store(false);
    }
}

void AudioEngine::Suspend() {
    std::lock_guard<std::mutex> ctrl(control_mutex_);
    device_suspended_.store(true);
    refresh_device_state();
}

void AudioEngine::Resume() {
    std::lock_guard<std::mutex> ctrl(control_mutex_);
    device_suspended_.store(false);
    refresh_device_state();
}

bool AudioEngine::IsAudioThread() const {
    SDL_ThreadID id = audio_thread_id_.load();
    return id != 0 && id == SDL_GetCurrentThreadID();
}

// ======== 命令处理线程 ========

void AudioEngine::command_processor() {
    command_thread_id_.store(SDL_GetCurrentThreadID());
    LL_MOE_CORE_INFO("AudioEngine: 命令处理线程已启动");

    while (is_running_.load()) {
        Command cmd;
        bool has_command = false;

        {
            std::unique_lock<std::mutex> lock(command_mutex_);
            command_cv_.wait_for(lock, std::chrono::milliseconds(MoeAudioCfg::COMMAND_TICK_MS),
                [this]() { return !command_queue_.empty() || !is_running_.load(); });

            if (!command_queue_.empty()) {
                cmd = std::move(command_queue_.front());
                command_queue_.pop();
                has_command = true;
            }
        }
        command_cv_.notify_all();   // 唤醒可能的入队等待方（队列空位相关）

        if (has_command) {
            process_command(cmd);
        }

        // 自愈 seek 超时挂起：落地恢复 Playing / 超过最终超时转 Error
        poll_pending_seek();

        // 周期自愈：每轮（≤10ms）对齐一次设备状态。自然播完、淡出完成等
        // 漏网转换自动收敛，正确性不依赖任何单一事件的时序。
        refresh_device_state();

        // 回收退役音效：命令线程消费回收队列并析构（音频线程永不析构音效对象）。
        // 环空时为一次原子读，常态近零成本。
        for (int i = 0; i < MAX_CHANNELS; ++i) {
            channels_[i].pre_effects.reclaim();
        }
        global_effects_.reclaim();

        // 资源淘汰单点执行：消费到期标志（update 线程投递），无到期零成本
        if (data_manager_) {
            data_manager_->poll_eviction();
        }
    }

    command_thread_id_.store(0);
    abort_pending_commands();   // 退出前释放全部等待方，避免永久挂起
    LL_MOE_CORE_INFO("AudioEngine: 命令处理线程正在退出");
}

void AudioEngine::process_command(const Command& cmd) {
    switch (cmd.type) {

    case CommandType::PLAY:
        if (cmd.channel == -1) {
            int ch = find_free_channel();
            if (ch != -1) {
                Play_ex(cmd.key, ch, cmd.loop_count);
            }
            else {
                LL_MOE_CORE_WARN("AudioEngine::process_command: 没有可用的空闲通道");
            }
        }
        else {
            Play_ex(cmd.key, cmd.channel, cmd.loop_count);
        }
        // 缓存清理计数：每 CLEANUP_INTERVAL 个 PLAY 命令在命令线程触发
        if (++operations_count_ >= CLEANUP_INTERVAL) {
            operations_count_.store(0);
            cleanup_audio_cache();
        }
        break;

    case CommandType::STOP: {
        int ch = find_channel_by_key(cmd.key);
        if (ch != -1) {
            {
                std::lock_guard<std::mutex> lock(channels_[ch].setup_mutex);
                channels_[ch].state.store(MOE_AudioState::Stoped);
                channels_[ch].is_active.store(false);
                channels_[ch].source_.reset();
                channels_[ch].pending_seek_gen_.store(0);
                channels_[ch].seek_hold_deadline_.store(0);
            }
            channels_[ch].read_position.store(0);
            channels_[ch].samples_played.store(0);

            execute_pending_callbacks(ch);

            update_stream_bindings();
            stop_audio_device_if_idle();
        }
        break;
    }

    case CommandType::PAUSE: {
        int ch = find_channel_by_key(cmd.key);
        if (ch != -1) {
            if (cmd.pause_action < 0) {
                PauseChannel(ch);                              // 旧 toggle 语义
            }
            else {
                SetChannelPaused(ch, cmd.pause_action == 1);  // 幂等 set-state
            }
        }
        break;
    }

    case CommandType::SET_VOLUME: {
        int ch = find_channel_by_key(cmd.key);
        if (ch != -1) {
            float clamped = std::clamp(cmd.volume, 0.0f, 1.0f);
            channels_[ch].volume.store(clamped);
            if (channels_[ch].stream) {
                SDL_SetAudioStreamGain(channels_[ch].stream, clamped);
            }
        }
        break;
    }

    case CommandType::SET_LOOP: {
        int ch = find_channel_by_key(cmd.key);
        if (ch != -1) {
            channels_[ch].loop_count.store(cmd.loop_count);
            // 同步到源（源持有 loop 副本用于回绕）
            std::lock_guard<std::mutex> lock(channels_[ch].setup_mutex);
            if (auto* src = channels_[ch].get_source()) {
                src->set_loop_count(cmd.loop_count);
            }
        }
        break;
    }

    case CommandType::SEEK: {
        int ch = (cmd.channel == -1) ? find_channel_by_key(cmd.key) : cmd.channel;
        if (ch == -1 || ch >= MAX_CHANNELS) break;
        AudioChannel& channel = channels_[ch];

        // 整段持 setup_mutex：串行化用户线程 play_on_channel/stop_channel 对 source_ 的写
        std::lock_guard<std::mutex> lock(channel.setup_mutex);

        MOE_AudioState prev = channel.state.load();
        if (prev != MOE_AudioState::Playing && prev != MOE_AudioState::Paused) {
            break;  // Stoped/Completed/Error：无进行中播放头，no-op
        }

        IPlaybackSource* source = channel.get_source();
        if (!source) break;

        // 目标帧：ms→帧（源采样率），clamp 到 [0, total]
        int64_t ms = cmd.seek_ms;
        if (ms < 0) ms = 0;
        uint64_t total = source->get_total_frames();
        uint64_t target = source->ms_to_frames(static_cast<int>(ms));
        if (target > total) target = total;

        // 先置 Paused，再解绑音频流并等待正在执行的音频回调返回；
        // 此后音频线程不再访问播放源。等待来自 SDL_UnbindAudioStreams 的设备锁
        // （音频线程执行回调期间持有该锁）。此等待依赖 SDL 内部实现，
        // 升级 SDL 版本时需要复核。
        channel.state.store(MOE_AudioState::Paused);
        update_stream_bindings();

        // 动源（同步置位置 + 信号填充线程重定位 + 等回执，可能超时）+
        // 发布位置快照 + 取消一次性效果（淡入/淡出），保留持续效果
        bool seek_ok = source->seek(target);
        channel.read_position.store(target);  // 位置同步发布：get_position 立即=target，挂起期不滞后
        channel.pre_effects.remove_transients(IsAudioThread());

        // 清定时同步回调（时间线跳走），留结束回调
        {
            std::lock_guard<std::mutex> qlock(channel.queue_mutex);
            while (!channel.sync_queue.empty()) channel.sync_queue.pop();
        }

        if (seek_ok) {
            // 落地：恢复原态，重新绑定 + 曾播放则确保设备运行
            channel.state.store(prev);
            update_stream_bindings();
            if (prev == MOE_AudioState::Playing) {
                ensure_audio_device_running();
            }
        }
        else if (prev == MOE_AudioState::Playing) {
            // 超时且原在播：保持 Paused 状态（不回滚、不恢复），命令线程
            // 周期轮询确认 seek 落地后恢复 Playing；
            // 超过最终超时转 Error。prev==Paused 超时无需挂起：音频本就静止，fill reset 无竞态。
            channel.pending_seek_gen_.store(source->pending_generation());
            auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            channel.seek_hold_deadline_.store(now + MoeAudioCfg::PREFETCH_SEEK_STUCK_MS);
        }
        break;
    }

    case CommandType::RESET: {
        bool ok = false;
        try {
            reset_runtime_state();
            ok = true;
        }
        catch (...) {
            LL_MOE_CORE_ERROR("AudioEngine: RESET 命令执行异常");
        }
        // 无论成功与否都必须唤醒等待方，避免 Reset() 永久阻塞
        if (cmd.completion) {
            {
                std::lock_guard<std::mutex> lock(cmd.completion->mutex);
                cmd.completion->done = true;
                cmd.completion->ok = ok;
            }
            cmd.completion->cv.notify_all();
        }
        break;
    }
    }
}

void AudioEngine::submit_command(const Command& cmd) {
    std::lock_guard<std::mutex> lock(command_mutex_);

    if (command_queue_.size() < MAX_COMMAND_QUEUE_SIZE) {
        command_queue_.push(cmd);
        command_cv_.notify_one();
    }
    else {
        LL_MOE_CORE_WARN("AudioEngine::submit_command: 命令队列已满，丢弃当前命令");
    }
}

// ======== SDL 音频回调 ========

void SDLCALL AudioEngine::stream_callback(void* userdata, SDL_AudioStream* stream,
    int additional_amount, int total_amount) {
    // 记录音频回调线程 ID（供 C 接口做线程检查；写入恒定值，开销可忽略）
    AudioEngine* engine = Instance();
    engine->audio_thread_id_.store(SDL_GetCurrentThreadID());

    auto* channel = static_cast<AudioChannel*>(userdata);
    if (!channel) {
        std::vector<uint8_t> silence(additional_amount, 0);
        SDL_PutAudioStreamData(stream, silence.data(), additional_amount);
        return;
    }

    if (engine) {
        engine->handle_stream_data(channel, stream, additional_amount);
    }
}

void AudioEngine::handle_stream_data(AudioChannel* channel,
    SDL_AudioStream* stream,
    int additional_amount) {
    if (!is_running_.load() || !channel) {
        std::vector<uint8_t> silence(additional_amount, 0);
        SDL_PutAudioStreamData(stream, silence.data(), additional_amount);
        return;
    }

    MOE_AudioState state = channel->state.load();
    if (state != MOE_AudioState::Playing) {
        std::vector<uint8_t> silence(additional_amount, 0);
        SDL_PutAudioStreamData(stream, silence.data(), additional_amount);
        return;
    }

    IPlaybackSource* source = channel->get_source();
    if (!source || !source->is_valid()) {
        channel->is_active.store(false);
        channel->state.store(MOE_AudioState::Error);
        return;
    }

    int bytes_per_frame = source->get_bytes_per_frame();
    if (bytes_per_frame <= 0) {
        channel->is_active.store(false);
        channel->state.store(MOE_AudioState::Error);
        return;
    }

    int channels_out = device_spec_.channels;

    // 计算需要生成的帧数
    int bytes_per_output_frame = (SDL_AUDIO_BITSIZE(device_spec_.format) / 8) * channels_out;
    if (bytes_per_output_frame <= 0) return;

    uint64_t frame_count = additional_amount / bytes_per_output_frame;
    if (frame_count == 0) return;

    // 确保临时缓冲区足够
    uint64_t temp_size = frame_count * channels_out * sizeof(float);
    ensure_temp_buffer_size(temp_size);

    auto* float_buffer = reinterpret_cast<float*>(temp_buffer_.data());
    std::fill_n(float_buffer, frame_count * channels_out, 0.0f);

    // 读源：单次非阻塞 read_available（源内部跨 loop 回绕）；0 = underrun 或 finished
    uint64_t read_size = frame_count * bytes_per_frame;
    if (temp_buffer_.size() < read_size + temp_size) {
        temp_buffer_.resize(read_size + temp_size);
        float_buffer = reinterpret_cast<float*>(temp_buffer_.data());
    }
    uint8_t* raw_buf = temp_buffer_.data() + temp_size;  // 使用缓冲末尾
    uint64_t frames_read = source->read_available(raw_buf, frame_count);

    if (frames_read == 0 && source->finished()) {
        // Completed 通道保留数据引用（协同所有权），由通道复用/停止/清理释放；
        // 音频线程不写字段——本行起只触碰原子量与队列。本回调输出静音（已零填充）。
        channel->state.store(MOE_AudioState::Completed);
        channel->is_active.store(false);
        execute_pending_callbacks(static_cast<int>(channel - channels_.data()));
    }

    // 格式转换: 源格式 → F32，并混合到输出缓冲（流式恒 F32，PCM 各格式）
    SDL_AudioSpec src_spec = source->get_audio_spec();
    int src_channels = src_spec.channels;

    switch (src_spec.format) {
    case SDL_AUDIO_S16: {
        const auto* src = reinterpret_cast<const int16_t*>(raw_buf);
        for (uint64_t i = 0; i < frames_read; ++i) {
            for (int ch = 0; ch < channels_out; ++ch) {
                int src_ch = ch % src_channels;
                float sample = src[i * src_channels + src_ch] / 32768.0f;
                float_buffer[i * channels_out + ch] += sample;
            }
        }
        break;
    }
    case SDL_AUDIO_S32: {
        const auto* src = reinterpret_cast<const int32_t*>(raw_buf);
        for (uint64_t i = 0; i < frames_read; ++i) {
            for (int ch = 0; ch < channels_out; ++ch) {
                int src_ch = ch % src_channels;
                float sample = src[i * src_channels + src_ch] / 2147483648.0f;
                float_buffer[i * channels_out + ch] += sample;
            }
        }
        break;
    }
    case SDL_AUDIO_F32: {
        const auto* src = reinterpret_cast<const float*>(raw_buf);
        for (uint64_t i = 0; i < frames_read; ++i) {
            for (int ch = 0; ch < channels_out; ++ch) {
                int src_ch = ch % src_channels;
                float sample = src[i * src_channels + src_ch];
                float_buffer[i * channels_out + ch] += sample;
            }
        }
        break;
    }
    case SDL_AUDIO_U8: {
        const auto* src = reinterpret_cast<const uint8_t*>(raw_buf);
        for (uint64_t i = 0; i < frames_read; ++i) {
            for (int ch = 0; ch < channels_out; ++ch) {
                int src_ch = ch % src_channels;
                float sample = (src[i * src_channels + src_ch] - 128) / 128.0f;
                float_buffer[i * channels_out + ch] += sample;
            }
        }
        break;
    }
    case SDL_AUDIO_S8: {
        const auto* src = reinterpret_cast<const int8_t*>(raw_buf);
        for (uint64_t i = 0; i < frames_read; ++i) {
            for (int ch = 0; ch < channels_out; ++ch) {
                int src_ch = ch % src_channels;
                float sample = src[i * src_channels + src_ch] / 128.0f;
                float_buffer[i * channels_out + ch] += sample;
            }
        }
        break;
    }
    default:
        break;
    }

    // 更新位置：源已由 read_available 推进；read_position 发布源位置快照
    uint64_t new_samples = channel->samples_played.load() + frames_read;
    channel->read_position.store(source->position());
    channel->samples_played.store(new_samples);

    // 检查定时回调
    uint64_t current_time_ms = static_cast<uint64_t>(new_samples * time_per_frame_ms_.load());
    int channel_id = static_cast<int>(channel - channels_.data());
    check_sync_callbacks(channel_id, current_time_ms);

    // 排空音效操作（按提交顺序应用）并执行通道效果链
    // （始终处理满帧，静音也经过效果链，保证混响/回声的尾部自然衰减）
    channel->pre_effects.drain_and_process(float_buffer, static_cast<int>(frame_count),
        channels_out, device_spec_.freq);

    // 淡出完成后停止通道 (不在回调内解绑流，避免与 SDL 内部锁死锁)
    if (channel->fade_out_done.load()) {
        channel->fade_out_done.store(false);
        channel->state.store(MOE_AudioState::Stoped);
        channel->is_active.store(false);
        // 保留数据引用与 audio_key（与 STOP 通道行为一致）；
        // 音频线程不写数据字段——本行起只触碰原子量与队列
        execute_pending_callbacks(channel_id);
        // 注：此处不做任何设备操作——音频回调线程禁止触碰设备状态
        // （优先级反转入口），设备停表由命令线程的周期 refresh 收敛
    }

    // 将 F32 缓冲转换为设备输出格式并送入 stream（满帧输出，欠载/结束补静音）
    uint64_t total_frames = frame_count;
    uint64_t output_bytes = total_frames * bytes_per_output_frame;

    std::vector<uint8_t> output_buffer(output_bytes);

    switch (device_spec_.format) {
    case SDL_AUDIO_F32: {
        auto* out = reinterpret_cast<float*>(output_buffer.data());
        std::memcpy(out, float_buffer, output_bytes);
        break;
    }
    case SDL_AUDIO_S16: {
        auto* out = reinterpret_cast<int16_t*>(output_buffer.data());
        for (uint64_t i = 0; i < total_frames * channels_out; ++i) {
            float sample = std::clamp(float_buffer[i], -1.0f, 1.0f);
            out[i] = static_cast<int16_t>(sample * 32767.0f);
        }
        break;
    }
    case SDL_AUDIO_S32: {
        auto* out = reinterpret_cast<int32_t*>(output_buffer.data());
        for (uint64_t i = 0; i < total_frames * channels_out; ++i) {
            float sample = std::clamp(float_buffer[i], -1.0f, 1.0f);
            out[i] = static_cast<int32_t>(sample * 2147483647.0);
        }
        break;
    }
    default:
        // 不支持的格式，输出静音
        std::fill(output_buffer.begin(), output_buffer.end(), 0);
        break;
    }

    SDL_PutAudioStreamData(stream, output_buffer.data(),
        static_cast<int>(output_buffer.size()));
}

// PostMix 回调

void SDLCALL AudioEngine::postmix_callback_wrapper(void* userdata,
    const SDL_AudioSpec* /*spec*/,
    float* buffer,
    int buflen) {
    auto* engine = static_cast<AudioEngine*>(userdata);
    if (!engine) return;

    std::lock_guard<std::mutex> lock(engine->postmix_mutex_);

    // 应用全局效果链
    int frames = buflen / (SDL_AUDIO_BITSIZE(SDL_AUDIO_F32) / 8);
    int channels = 2; // 默认立体声
    if (engine->device_spec_.channels > 0) {
        channels = engine->device_spec_.channels;
    }
    frames /= channels;

    // 排空全局音效操作（按提交顺序应用）后执行全局效果链
    // 注：全局链仅设备运行时排空——挂起/无活跃通道期间的操作停环待恢复
    engine->global_effects_.drain_and_process(buffer, frames, channels,
                                               engine->device_spec_.freq);

    // 调用用户自定义 PostMix 回调
    if (engine->postmix_callback_) {
        engine->postmix_callback_(buffer, frames, channels, engine->device_spec_.freq);
    }
}

// ======== 同步回调 ========

void AudioEngine::check_sync_callbacks(int channel_id, uint64_t current_time_ms) {
    AudioChannel& channel = channels_[channel_id];

    std::lock_guard<std::mutex> lock(channel.queue_mutex);

    while (!channel.sync_queue.empty()) {
        const auto& sf = channel.sync_queue.front();
        if (sf.ms >= 0 && current_time_ms >= static_cast<uint64_t>(sf.ms)) {
            if (sf.call_back) {
                try {
                    sf.call_back();
                }
                catch (const std::exception& e) {
                    LL_MOE_CORE_ERROR("AudioEngine::check_sync: 回调函数发生异常: {}",
                        e.what());
                }
                catch (...) {
                    LL_MOE_CORE_ERROR("AudioEngine::check_sync: 发生未知异常");
                }
            }
            channel.sync_queue.pop();
        }
        else {
            break;
        }
    }
}

void AudioEngine::execute_pending_callbacks(int channel_id) {
    AudioChannel& channel = channels_[channel_id];

    std::lock_guard<std::mutex> lock(channel.queue_mutex);

    for (const auto& sf : channel.pending_callbacks) {
        if (sf.call_back) {
            try {
                sf.call_back();
            }
            catch (const std::exception& e) {
                LL_MOE_CORE_ERROR("AudioEngine::execute_pending: 回调函数发生异常: {}",
                    e.what());
            }
            catch (...) {
                LL_MOE_CORE_ERROR("AudioEngine::execute_pending: 发生未知异常");
            }
        }
    }
    channel.pending_callbacks.clear();
}

// ======== 音频数据管理 ========

std::shared_ptr<AudioBase> AudioEngine::get_audio_data(AudioKey key) {
    const uint64_t generation = cache_generation_.load();

    {   // 1. 锁内查缓存（短暂持锁）；命中时也执行 flush，确保待处理回调能到达 AudioBase
        std::lock_guard<std::mutex> lock(cache_mutex_);
        auto it = audio_cache_.find(key);
        if (it != audio_cache_.end()) {
            if (data_manager_) {
                data_manager_->flush_callbacks(key, it->second.get());
            }
            return it->second;
        }
    }

    if (!data_manager_) return nullptr;

    // 2. 锁外懒加载：锁顺序只剩 map→cache 一个方向。
    //    管理器在 map 锁内幂等——并发两次未命中时，后到者命中先到者刚创建的对象，
    //    返回同一实例。
    std::shared_ptr<AudioBase> data = data_manager_->get_audio_data(key, device_freq_.load());
    if (!data || !data->is_valid()) return nullptr;

    {   // 3. 锁内写缓存；若期间发生过清缓存则放弃写入（旧代对象不回填）
        std::lock_guard<std::mutex> lock(cache_mutex_);
        if (cache_generation_.load() == generation) {
            audio_cache_[key] = data;
        }
    }
    return data;
}

void AudioEngine::cleanup_audio_cache() {
    std::vector<std::shared_ptr<AudioBase>> evicted;

    {
        std::lock_guard<std::mutex> lock(cache_mutex_);

        for (auto it = audio_cache_.begin(); it != audio_cache_.end();) {
            bool in_use = false;
            for (int i = 0; i < MAX_CHANNELS; ++i) {
                std::lock_guard<std::mutex> ch_lock(channels_[i].setup_mutex);
                if (auto* pc = dynamic_cast<PcmPlaybackSource*>(channels_[i].source_.get())) {
                    if (pc->get_pcm().get() == it->second.get() &&
                        channels_[i].is_active.load()) {
                        in_use = true;
                        break;
                    }
                }
            }
            if (!in_use) {
                evicted.push_back(std::move(it->second));
                it = audio_cache_.erase(it);
            }
            else {
                ++it;
            }
        }
    }
    // 出锁析构：命令线程、无锁持有；末引用若仍被通道持有则对象存活（协同所有权）
    evicted.clear();
}

void AudioEngine::on_resource_evicting(AudioKey key) {
    // 淘汰方不触碰通道字段：通道持有的共享引用由通道自身生命周期释放
    // （复用/停止/清理），对象存活由协同所有权保证
    std::lock_guard<std::mutex> lock(cache_mutex_);
    audio_cache_.erase(key);
}

int AudioEngine::find_free_channel() {
    for (int i = 0; i < MAX_CHANNELS; ++i) {
        if (!channels_[i].is_active.load()) {
            return i;
        }
    }
    return -1;
}

int AudioEngine::find_channel_by_key(AudioKey key) {
    // 逐通道短锁读取 audio_key；返回时锁已释放
    for (int i = 0; i < MAX_CHANNELS; ++i) {
        std::lock_guard<std::mutex> lock(channels_[i].setup_mutex);
        if (channels_[i].audio_key == key) {
            return i;
        }
    }
    return -1;
}

void AudioEngine::ensure_temp_buffer_size(uint64_t size) {
    if (temp_buffer_.size() < size) {
        temp_buffer_.resize(size * 2);
    }
}
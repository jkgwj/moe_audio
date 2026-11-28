// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "resource/audio_data_manager.h"
#include "pack/pack_registry.h"
#include "LL_MOE_LOG.h"
#include "engine/audio_engine.h"
#include "pack/packaged_stream_audio.h"
#include "data/sources/file_stream_audio.h"
#include "resource/detail/audio_resource_manifest.h"
#include <SDL3/SDL_audio.h>
#include <cstdlib>
#include <vector>

// MOE_AudioFormat → SDL_AudioFormat
static SDL_AudioFormat _to_sdl_format(MOE_AudioFormat format) {
    switch (format) {
    case MOE_AudioFormat::F32: return SDL_AUDIO_F32;
    case MOE_AudioFormat::S16: return SDL_AUDIO_S16;
    case MOE_AudioFormat::S32: return SDL_AUDIO_S32;
    }
    return SDL_AUDIO_F32;
}

AudioDataManager::AudioDataManager() {
    arm_eviction_timer();
    LL_MOE_INFO("AudioDataManager: 初始化完成");
}

AudioDataManager::~AudioDataManager() {
    Free();
}

AudioDataManager* AudioDataManager::Instance() {
    static AudioDataManager instance;  // C++11 保证线程安全
    return &instance;
}

void AudioDataManager::Free() {
    {
        std::lock_guard<std::mutex> lock(map_mutex_);

        // 释放普通缓存
        for (auto& pair : audio_map_) {
            if (pair.second) {
                pair.second->free();
            }
        }
        audio_map_.clear();

        // 释放常驻缓存
        for (auto& pair : pinned_audio_map_) {
            if (pair.second) {
                pair.second->free();
            }
        }
        pinned_audio_map_.clear();

        registry_.clear();
        pinned_registry_.clear();
        manual_audio_map_.clear();
    }

    {
        std::lock_guard<std::mutex> lock(pending_sync_mutex_);
        while (!pending_sync_callbacks_.empty()) {
            pending_sync_callbacks_.pop();
        }
    }

    eviction_timer_.Free();
    evict_due_.store(false);
    engine_ = nullptr;

    LL_MOE_INFO("AudioDataManager: 已释放全部资源");
}

void AudioDataManager::set_engine(AudioEngine* engine) {
    engine_ = engine;
    LL_MOE_INFO("AudioDataManager: 引擎指针已注入");
}

void AudioDataManager::set_unpack_key(const std::string& key) {
    unpack_key_ = key;
    LL_MOE_INFO("AudioDataManager: 全局解包口令已设置");
}

// 加载资源（立即执行）

bool AudioDataManager::load_audio(AudioKey key, const std::string& file_path,
                                  const std::string& pack_format) {
    return load_audio_ex(key, file_path, pack_format, MOE_AudioFormat::F32);
}

bool AudioDataManager::load_audio_ex(AudioKey key, const std::string& file_path,
                                     const std::string& pack_format,
                                     MOE_AudioFormat target_format) {
    std::lock_guard<std::mutex> lock(map_mutex_);

    // 检查是否已加载
    if (pinned_audio_map_.find(key) != pinned_audio_map_.end() ||
        audio_map_.find(key) != audio_map_.end()) {
        LL_MOE_WARN("AudioDataManager::load_audio_ex: key已存在，跳过重复加载");
        return false;
    }

    const std::string credential =
        pack_format.empty() ? std::string() : unpack_key_;

    AudioBase* audio = load_audio_impl(file_path, pack_format, credential, target_format);
    if (!audio) {
        return false;
    }

    audio_map_[key].reset(audio);

    // 检查活跃资源上限
    if (count_active_resources() > MoeAudioCfg::MAX_ACTIVE_RESOURCES) {
        LL_MOE_WARN("AudioDataManager::load_audio_ex: 活跃资源超过13，触发清理");
        evict_inactive_resources();
        eviction_timer_.restrat();
    }

    return true;
}

// 注册资源：只记录元数据不加载，首次播放时懒加载

bool AudioDataManager::register_audio(AudioKey key, const std::string& file_path,
                                      MOE_AudioType type, const std::string& pack_format) {
    std::lock_guard<std::mutex> lock(map_mutex_);

    AudioResourceEntry entry;
    entry.key = key;
    entry.file_path = file_path;
    entry.type = type;
    entry.pack_format = pack_format;

    registry_[key] = entry;
    LL_MOE_INFO("AudioDataManager::register_audio: 已注册资源元数据");
    return true;
}

// 注册常驻资源（只记录元数据，init() 时统一加载）

bool AudioDataManager::register_pinned_audio(AudioKey key, const std::string& file_path,
                                             MOE_AudioType type, const std::string& pack_format) {
    std::lock_guard<std::mutex> lock(map_mutex_);

    AudioResourceEntry entry;
    entry.key = key;
    entry.file_path = file_path;
    entry.type = type;
    entry.pack_format = pack_format;

    pinned_registry_[key] = entry;
    LL_MOE_INFO("AudioDataManager::register_pinned_audio: 已注册常驻资源元数据");
    return true;
}

// 初始化：加载所有常驻资源

void AudioDataManager::init(int sample_rate) {
    // 先取注册表快照，锁外解码，最后整体替换常驻缓存
    std::vector<std::pair<AudioKey, AudioResourceEntry>> entries;
    {
        std::lock_guard<std::mutex> lock(map_mutex_);
        entries.reserve(pinned_registry_.size());
        for (const auto& pair : pinned_registry_) {
            entries.push_back(pair);
        }
    }

    std::unordered_map<AudioKey, std::shared_ptr<AudioBase>> new_pinned;
    for (const auto& [key, entry] : entries) {
        AudioBase* audio = create_audio_source(entry, sample_rate);

        if (audio && audio->is_valid()) {
            new_pinned[key].reset(audio);
            LL_MOE_INFO("AudioDataManager::init: 常驻资源加载成功 key={}", key);
        } else {
            LL_MOE_ERROR("AudioDataManager::init: 常驻资源加载失败 key={}", key);
            delete audio;
        }
    }

    std::unordered_map<AudioKey, std::shared_ptr<AudioBase>> old;
    size_t loaded = 0;
    {
        std::lock_guard<std::mutex> lock(map_mutex_);
        old.swap(pinned_audio_map_);
        pinned_audio_map_ = std::move(new_pinned);
        loaded = pinned_audio_map_.size();
    }
    // 锁外析构：旧常驻对象若仍被通道/宿主持有则继续存活（协同所有权）
    old.clear();

    LL_MOE_INFO("AudioDataManager::init: 常驻资源初始化完成，共加载 {} 个", loaded);
}

bool AudioDataManager::PrepareRegistry(const std::string& json_path,
                                       PreparedRegistry& out) {
    auto manifest = parse_audio_manifest(json_path);
    if (!manifest) {
        LL_MOE_ERROR("AudioDataManager::PrepareRegistry: 解析清单失败 '{}'", json_path);
        return false;
    }
    out.manifest = std::move(*manifest);
    return true;
}

bool AudioDataManager::CommitRegistry(PreparedRegistry&& prepared, int sample_rate) {
    const AudioResourceOut& manifest = prepared.manifest;

    // 1. 锁外构建新注册表与常驻缓存（解码可能较慢，不持 map 锁）
    std::unordered_map<AudioKey, AudioResourceEntry> new_registry;
    std::unordered_map<AudioKey, AudioResourceEntry> new_pinned_registry;
    for (const auto& [mod, res_data] : manifest.ResourceMap) {
        for (const auto& entry : res_data.data) {
            AudioResourceEntry full = entry;
            full.file_path = manifest.BasePath + entry.file_path;

            if (mod == _AudioMgrMod::Pinned) {
                new_pinned_registry[full.key] = std::move(full);
            } else {
                // Lazy / Manual 均按普通懒加载资源登记
                new_registry[full.key] = std::move(full);
            }
        }
    }

    std::unordered_map<AudioKey, std::shared_ptr<AudioBase>> new_pinned;
    for (const auto& [key, entry] : new_pinned_registry) {
        AudioBase* audio = create_audio_source(entry, sample_rate);
        if (audio && audio->is_valid()) {
            new_pinned[key].reset(audio);
        } else {
            LL_MOE_ERROR("AudioDataManager::CommitRegistry: 常驻资源加载失败 key={}", key);
            delete audio;
        }
    }

    // 2. 整体替换：锁内 swap，旧容器锁外析构（不调用 free，靠协同所有权）
    std::unordered_map<AudioKey, std::shared_ptr<AudioBase>> old_normal;
    std::unordered_map<AudioKey, std::shared_ptr<AudioBase>> old_pinned;
    size_t lazy_count = 0;
    size_t pinned_count = 0;
    {
        std::lock_guard<std::mutex> lock(map_mutex_);
        old_normal.swap(audio_map_);
        old_pinned.swap(pinned_audio_map_);
        registry_ = std::move(new_registry);
        pinned_registry_ = std::move(new_pinned_registry);
        pinned_audio_map_ = std::move(new_pinned);
        manual_audio_map_.clear();
        evict_due_.store(false);
        lazy_count = registry_.size();
        pinned_count = pinned_registry_.size();
    }
    old_normal.clear();
    old_pinned.clear();

    // 3. 旧代未消费的同步回调不继承到新注册表
    {
        std::lock_guard<std::mutex> lock(pending_sync_mutex_);
        while (!pending_sync_callbacks_.empty()) {
            pending_sync_callbacks_.pop();
        }
    }

    // 4. 引擎侧缓存失效（含代际推进，阻止在途懒加载回填旧对象）
    if (engine_) {
        engine_->ClearAudioCache();
    }

    eviction_timer_.restrat();

    LL_MOE_INFO("AudioDataManager::CommitRegistry: 注册表替换完成，lazy={}，pinned={}",
                lazy_count, pinned_count);
    return true;
}

bool AudioDataManager::ReloadRegistry(const std::string& json_path, int sample_rate) {
    PreparedRegistry prepared;
    if (!PrepareRegistry(json_path, prepared)) {
        return false;
    }
    return CommitRegistry(std::move(prepared), sample_rate);
}

bool AudioDataManager::load_audio_manifest(const std::string& json_path,
                                           int sample_rate) {
    return ReloadRegistry(json_path, sample_rate);
}

// 引擎核心接口

std::shared_ptr<AudioBase> AudioDataManager::get_audio_data(AudioKey key,
                                                           int sample_rate) {
    std::lock_guard<std::mutex> lock(map_mutex_);
    std::shared_ptr<AudioBase> result;

    // 查常驻
    auto pinned_it = pinned_audio_map_.find(key);
    if (pinned_it != pinned_audio_map_.end()) {
        result = pinned_it->second;
    }
    // 查普通缓存
    else {
        auto cache_it = audio_map_.find(key);
        if (cache_it != audio_map_.end()) {
            result = cache_it->second;
        }
    }

    // 查注册表（懒加载）
    if (!result) {
        auto reg_it = registry_.find(key);
        if (reg_it != registry_.end()) {
            AudioBase* audio = create_audio_source(reg_it->second, sample_rate);

            if (audio && audio->is_valid()) {
                result.reset(audio);
                audio_map_[key] = result;
                LL_MOE_INFO("AudioDataManager::get_audio_data: 懒加载资源成功 key={}", key);
            } else {
                LL_MOE_ERROR("AudioDataManager::get_audio_data: 懒加载资源失败 key={}", key);
                delete audio;
            }
        }
    }

    // 消费预添加回调队列中属于该 key 的回调
    if (result) {
        flush_callbacks(key, result.get());
    }

    return result;
}

// 同步回调接口

void AudioDataManager::add_sync_callback(AudioKey key, int ms,
                                         std::function<void()> callback) {
    std::lock_guard<std::mutex> lock(pending_sync_mutex_);
    pending_sync_callbacks_.push({key, {ms, std::move(callback)}});
}

void AudioDataManager::clear_sync_callbacks(AudioKey key) {
    // 清理预添加队列中属于该 key 的条目
    {
        std::lock_guard<std::mutex> lock(pending_sync_mutex_);
        std::queue<std::pair<AudioKey, _AudioSyncfunc>> new_queue;
        while (!pending_sync_callbacks_.empty()) {
            auto entry = pending_sync_callbacks_.front();
            pending_sync_callbacks_.pop();
            if (entry.first != key) {
                new_queue.push(std::move(entry));
            }
        }
        pending_sync_callbacks_ = std::move(new_queue);
    }

    // 清理已挂到 AudioBase 上的回调。只查缓存、不触发懒加载——懒加载会
    // 在未播放键上以原生率（rate=0）缓存 PCM，污染后续播放的重采样
    std::shared_ptr<AudioBase> audio;
    {
        std::lock_guard<std::mutex> lock(map_mutex_);
        auto pinned_it = pinned_audio_map_.find(key);
        if (pinned_it != pinned_audio_map_.end()) {
            audio = pinned_it->second;
        } else {
            auto cache_it = audio_map_.find(key);
            if (cache_it != audio_map_.end()) audio = cache_it->second;
        }
    }
    if (audio) {
        std::queue<_AudioSyncfunc> empty;
        std::swap(audio->info.sync_func_queue, empty);
    }
}

void AudioDataManager::flush_callbacks(AudioKey key, AudioBase* audio) {
    std::lock_guard<std::mutex> lock(pending_sync_mutex_);
    while (!pending_sync_callbacks_.empty()) {
        auto& front = pending_sync_callbacks_.front();
        if (front.first != key) {
            break;  // 遇到不同 key，停止消费
        }
        audio->info.sync_func_queue.push(std::move(front.second));
        pending_sync_callbacks_.pop();
    }
}

// 查询

bool AudioDataManager::is_loaded(AudioKey key) {
    std::lock_guard<std::mutex> lock(map_mutex_);

    if (pinned_audio_map_.find(key) != pinned_audio_map_.end()) return true;
    if (audio_map_.find(key) != audio_map_.end()) return true;
    if (registry_.find(key) != registry_.end()) return true;
    if (pinned_registry_.find(key) != pinned_registry_.end()) return true;

    return false;
}

size_t AudioDataManager::get_cache_count() {
    std::lock_guard<std::mutex> lock(map_mutex_);
    return audio_map_.size() + pinned_audio_map_.size();
}

void AudioDataManager::update(long long delta) {
    eviction_timer_.updata(delta);
}

void AudioDataManager::arm_eviction_timer() {
    // 到期只投递意图：实际淘汰由命令线程 poll_eviction 单点执行，
    // update 线程因此不触碰任何缓存锁与引擎对象
    eviction_timer_.set_wait_time(MoeAudioCfg::EVICTION_INTERVAL_MS);
    eviction_timer_.set_callback([this]() {
        evict_due_.store(true);
    });
    evict_due_.store(false);
}

void AudioDataManager::poll_eviction() {
    if (evict_due_.exchange(false)) {
        evict_inactive_resources();
    }
}

Timer* AudioDataManager::get_timer() {
    return &eviction_timer_;
}

// 内部：按注册条目创建音频数据源

AudioBase* AudioDataManager::create_audio_source(const AudioResourceEntry& entry,
                                                 int sample_rate) {
    switch (entry.type) {
    case MOE_AudioType::FileStream:
        return new FileStreamAudio(entry.file_path);

    case MOE_AudioType::PackagedStream: {
        auto provider = PackRegistry::Instance().find(entry.pack_format);
        if (!provider) {
            LL_MOE_ERROR("AudioDataManager::create_audio_source: 封包格式 '{}' 未注册，无法加载 {}",
                         entry.pack_format, entry.file_path);
            return nullptr;
        }
        return new PackagedStreamAudioData(entry.file_path, unpack_key_,
                                           std::move(provider));
    }

    default: {
        const std::string credential =
            entry.pack_format.empty() ? std::string() : unpack_key_;
        return load_audio_impl(entry.file_path, entry.pack_format, credential,
                               MOE_AudioFormat::F32, sample_rate);
    }
    }
}

// 内部：unpack + decode 核心流程

AudioBase* AudioDataManager::load_audio_impl(const std::string& file_path,
                                             const std::string& pack_format,
                                             const std::string& credential,
                                             MOE_AudioFormat target_format,
                                             int sample_rate) {
    unsigned char* pcm_data = nullptr;
    int pcm_size = 0;
    AudioDecodeInfo info;
    SDL_AudioSpec spec;

    if (!pack_format.empty()) {
        // 封包资源：provider 全量解包到内存，再解码
        auto provider = PackRegistry::Instance().find(pack_format);
        if (!provider) {
            LL_MOE_ERROR("AudioDataManager::load_audio_impl: 封包格式 '{}' 未注册，无法加载 {}",
                         pack_format, file_path);
            return nullptr;
        }

        void* encoded_data = nullptr;
        size_t encoded_size = 0;
        MOE_PackResult result = provider->unpack_to_memory(
            file_path.c_str(), credential.c_str(), &encoded_data, &encoded_size);
        if (result != MOE_PackResult::Ok || !encoded_data || encoded_size == 0) {
            LL_MOE_ERROR("AudioDataManager::load_audio_impl: 解包失败 {} (错误码 {})",
                         file_path, static_cast<int>(result));
            if (encoded_data) provider->free_buffer(encoded_data);
            return nullptr;
        }

        pcm_data = MOE_Decoder::decode_ex(
            static_cast<const unsigned char*>(encoded_data),
            static_cast<int>(encoded_size),
            pcm_size, info, target_format);
        provider->free_buffer(encoded_data);
        encoded_data = nullptr;

        if (!pcm_data) {
            LL_MOE_ERROR("AudioDataManager::load_audio_impl: 解码失败 {}", file_path);
            return nullptr;
        }
    } else {
        // 原始文件：直接解码
        pcm_data = MOE_Decoder::decode_from_file_ex(file_path, pcm_size, info, target_format);
        if (!pcm_data) {
            LL_MOE_ERROR("AudioDataManager::load_audio_impl: 文件解码失败 {}", file_path);
            return nullptr;
        }
    }

    spec.freq = info.sample_rate;
    spec.channels = info.channels;
    spec.format = _to_sdl_format(target_format);

    // 采样率归一：源率 ≠ 目标率时用 SDL 一次性转换重采样到目标率
    //（MOE_Decoder 已按源率解码，重采样只在我们这层做，不动自有库）
    unsigned char* final_data = pcm_data;
    int final_size = pcm_size;
    SDL_AudioSpec final_spec = spec;
    Uint8* converted = nullptr;
    int converted_len = 0;
    if (sample_rate != 0 && sample_rate != info.sample_rate) {
        SDL_AudioSpec dst_spec = spec;
        dst_spec.freq = sample_rate;
        if (SDL_ConvertAudioSamples(&spec, pcm_data, pcm_size, &dst_spec,
                                    &converted, &converted_len)) {
            final_data = converted;
            final_size = converted_len;
            final_spec = dst_spec;
        } else {
            LL_MOE_WARN("AudioDataManager::load_audio_impl: 重采样失败 {} {}→{}Hz，按源率加载",
                        file_path, info.sample_rate, sample_rate);
            converted = nullptr;
        }
    }

    AudioBase* audio = load_audio_from_raw(AudioKey{}, final_data, final_size, final_spec);
    if (converted) SDL_free(converted);
    free(pcm_data);

    return audio;
}

// 内部：从裸PCM数据构造

AudioBase* AudioDataManager::load_audio_from_raw(AudioKey key, unsigned char* data,
                                                 int size, const SDL_AudioSpec& spec) {
    (void)key;  // 参数保留，后续可能用于日志或其他用途

    if (!data || size <= 0) {
        LL_MOE_ERROR("AudioDataManager::load_audio_from_raw: 输入数据无效");
        return nullptr;
    }

    auto* pcm = new PCMAudioData(data, (uint64_t)size, spec);
    if (!pcm->is_valid()) {
        LL_MOE_ERROR("AudioDataManager::load_audio_from_raw: PCMAudioData构造失败");
        delete pcm;
        return nullptr;
    }

    return pcm;
}

// 内部：常驻资源管理

void AudioDataManager::pin_audio(AudioKey key) {
    std::lock_guard<std::mutex> lock(map_mutex_);

    auto it = audio_map_.find(key);
    if (it == audio_map_.end()) {
        LL_MOE_WARN("AudioDataManager::pin_audio: key不在普通缓存中");
        return;
    }

    pinned_audio_map_[key] = it->second;
    audio_map_.erase(it);
}

void AudioDataManager::unpin_audio(AudioKey key) {
    std::lock_guard<std::mutex> lock(map_mutex_);

    auto it = pinned_audio_map_.find(key);
    if (it == pinned_audio_map_.end()) {
        LL_MOE_WARN("AudioDataManager::unpin_audio: key不在常驻缓存中");
        return;
    }

    audio_map_[key] = it->second;
    pinned_audio_map_.erase(it);
}

// ======== 资源淘汰 ========

void AudioDataManager::evict_inactive_resources() {
    // 1. 锁内：判断活跃状态，收集非活跃条目的共享引用并从表中删除
    //    （锁内不调用 free/delete）
    std::vector<std::shared_ptr<AudioBase>> evicted;
    std::vector<AudioKey> evicted_keys;
    {
        std::lock_guard<std::mutex> lock(map_mutex_);

        for (auto it = audio_map_.begin(); it != audio_map_.end();) {
            if (!is_key_active(it->first)) {
                LL_MOE_INFO("AudioDataManager::evict_inactive_resources: 释放不活跃资源 key={}",
                            it->first);
                evicted.push_back(std::move(it->second));
                evicted_keys.push_back(it->first);
                it = audio_map_.erase(it);
            } else {
                ++it;
            }
        }
    }

    // 2. 释放锁后：逐个键清理引擎缓存条目。淘汰流程不触碰通道字段，
    //    通道持有的共享引用由通道自身生命周期释放。
    if (engine_) {
        for (const auto& key : evicted_keys) {
            engine_->on_resource_evicting(key);
        }
    }

    // 3. 释放锁后析构：如果最后一个引用仍被通道或调用方持有，对象继续存活；
    //    否则在命令线程、无锁持有时析构。
    evicted.clear();
}

bool AudioDataManager::is_key_active(AudioKey key) {
    if (!engine_) return false;

    MOE_AudioState state = engine_->get_state(key);
    return (state == MOE_AudioState::Playing || state == MOE_AudioState::Paused);
}

int AudioDataManager::count_active_resources() {
    int count = 0;
    for (const auto& pair : audio_map_) {
        if (is_key_active(pair.first)) {
            ++count;
        }
    }
    return count;
}

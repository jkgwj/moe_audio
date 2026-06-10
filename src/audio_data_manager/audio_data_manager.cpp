#include "audio_data_manager.h"
#define MOE_UNPACK_IMPLEMENTATION
#include "MoeUnpack.h"
#include "MoeStreamReader.h"
#include "MoeSharedStreamReader.h"
#include "LL_MOE_LOG.h"
#include "audio_engine.h"
#include "audio_data/moe_stream_audio.h"
#include "audio_data/moe_share_stream_audio.h"
#include "audio_data/file_stream_audio.h"
#include "serialization/audio_resource_manifest.h"
#include <SDL3/SDL_audio.h>
#include <cstdlib>

// MOE_AudioFormat → SDL_AudioFormat
static SDL_AudioFormat _to_sdl_format(MOE_AudioFormat format) {
    switch (format) {
    case MOE_AudioFormat::F32: return SDL_AUDIO_F32;
    case MOE_AudioFormat::S16: return SDL_AUDIO_S16;
    case MOE_AudioFormat::S32: return SDL_AUDIO_S32;
    }
    return SDL_AUDIO_F32;
}

AudioDataManager* AudioDataManager::instance = nullptr;

AudioDataManager::AudioDataManager() {
    // 设置1分钟过期计时器
    eviction_timer_.set_wait_time(1 * 60 * 1000);
    eviction_timer_.set_callback([this]() {
        evict_inactive_resources();
    });
    LL_MOE_INFO("AudioDataManager: 初始化完成");
}

AudioDataManager::~AudioDataManager() {
    Free();
}

AudioDataManager* AudioDataManager::Instance() {
    if (instance == nullptr) {
        instance = new AudioDataManager();
    }
    return instance;
}

void AudioDataManager::Free() {
    std::lock_guard<std::mutex> lock(map_mutex_);

    // 释放普通缓存
    for (auto& pair : audio_map_) {
        if (pair.second) {
            pair.second->free();
            delete pair.second;
        }
    }
    audio_map_.clear();

    // 释放常驻缓存
    for (auto& pair : pinned_audio_map_) {
        if (pair.second) {
            pair.second->free();
            delete pair.second;
        }
    }
    pinned_audio_map_.clear();

    registry_.clear();

    eviction_timer_.Free();
    engine_ = nullptr;

    if (shared_key_ready_) {
        sodium_memzero(shared_derived_key_, sizeof(shared_derived_key_));
        shared_key_ready_ = false;
    }

    LL_MOE_INFO("AudioDataManager: 已释放全部资源");
}

void AudioDataManager::set_engine(AudioEngine* engine) {
    engine_ = engine;
    LL_MOE_INFO("AudioDataManager: 引擎指针已注入");
}

void AudioDataManager::set_unpack_key(const std::string& key) {
    unpack_key_ = key;
    LL_MOE_INFO("AudioDataManager: 全局解包密钥已设置");
}

// 加载资源（立即执行）

bool AudioDataManager::load_audio(AudioKey key, const std::string& file_path,
                                  const std::string& unpack_key) {
    return load_audio_ex(key, file_path, unpack_key, MOE_AudioFormat::F32);
}

bool AudioDataManager::load_audio(AudioKey key, const std::string& file_path) {
    return load_audio_ex(key, file_path, MOE_AudioFormat::F32);
}

bool AudioDataManager::load_audio_ex(AudioKey key, const std::string& file_path,
                                     const std::string& unpack_key,
                                     MOE_AudioFormat target_format) {
    std::lock_guard<std::mutex> lock(map_mutex_);

    // 检查是否已加载
    if (pinned_audio_map_.find(key) != pinned_audio_map_.end() ||
        audio_map_.find(key) != audio_map_.end()) {
        LL_MOE_WARN("AudioDataManager::load_audio_ex: key已存在，跳过重复加载");
        return false;
    }

    AudioBase* audio = load_audio_impl(file_path, unpack_key, target_format);
    if (!audio) {
        return false;
    }

    audio_map_[key] = audio;

    // 检查活跃资源上限
    if (count_active_resources() > 13) {
        LL_MOE_WARN("AudioDataManager::load_audio_ex: 活跃资源超过13，触发清理");
        evict_inactive_resources();
        eviction_timer_.restrat();
    }

    return true;
}

bool AudioDataManager::load_audio_ex(AudioKey key, const std::string& file_path,
                                     MOE_AudioFormat target_format) {
    std::lock_guard<std::mutex> lock(map_mutex_);

    if (pinned_audio_map_.find(key) != pinned_audio_map_.end() ||
        audio_map_.find(key) != audio_map_.end()) {
        LL_MOE_WARN("AudioDataManager::load_audio_ex: key已存在，跳过重复加载");
        return false;
    }

    AudioBase* audio = load_audio_impl(file_path, "", target_format);
    if (!audio) {
        return false;
    }

    audio_map_[key] = audio;

    if (count_active_resources() > 13) {
        LL_MOE_WARN("AudioDataManager::load_audio_ex: 活跃资源超过13，触发清理");
        evict_inactive_resources();
        eviction_timer_.restrat();
    }

    return true;
}

// 注册资源：只记录元数据不加载，首次播放时懒加载

bool AudioDataManager::register_audio(AudioKey key, const std::string& file_path,
                                      MOE_AudioType type, bool no_pack) {
    std::lock_guard<std::mutex> lock(map_mutex_);

    AudioResourceEntry entry;
    entry.key = key;
    entry.file_path = file_path;
    entry.type = type;
    entry.no_pack = no_pack;

    registry_[key] = entry;
    LL_MOE_INFO("AudioDataManager::register_audio: 已注册资源元数据");
    return true;
}

// 注册常驻资源（只记录元数据，init() 时统一加载）

bool AudioDataManager::register_pinned_audio(AudioKey key, const std::string& file_path,
                                             MOE_AudioType type, bool no_pack) {
    std::lock_guard<std::mutex> lock(map_mutex_);

    AudioResourceEntry entry;
    entry.key = key;
    entry.file_path = file_path;
    entry.type = type;
    entry.no_pack = no_pack;

    pinned_registry_[key] = entry;
    LL_MOE_INFO("AudioDataManager::register_pinned_audio: 已注册常驻资源元数据");
    return true;
}

// 初始化：加载所有常驻资源

void AudioDataManager::init() {
    std::lock_guard<std::mutex> lock(map_mutex_);

    for (const auto& pair : pinned_registry_) {
        const auto& entry = pair.second;
        std::string key_to_use = entry.no_pack ? "" : unpack_key_;

        AudioBase* audio = nullptr;
        switch (entry.type) {
        case MOE_AudioType::MoeAudioStream: {
            auto* moe = new MoeStreamAudioData(entry.file_path, key_to_use);
            moe->prepare_key();
            audio = moe;
            break;
        }
        case MOE_AudioType::MoeAudioStreamShare: {
            if (!shared_key_ready_) {
                if (MoeSharedStreamReader::derive_key(
                        entry.file_path.c_str(), key_to_use.c_str(),
                        shared_derived_key_)) {
                    shared_key_ready_ = true;
                    LL_MOE_INFO("AudioDataManager::init: 共享密钥已派生");
                } else {
                    LL_MOE_ERROR("AudioDataManager::init: 共享密钥派生失败 {}",
                                entry.file_path);
                    break;
                }
            }
            auto* moe = new MoeShareStreamAudioData(entry.file_path);
            moe->set_derived_key(shared_derived_key_);
            audio = moe;
            break;
        }
        case MOE_AudioType::FileStream:
            audio = new FileStreamAudio(entry.file_path);
            break;
        default:
            audio = load_audio_impl(entry.file_path, key_to_use, MOE_AudioFormat::F32);
            break;
        }

        if (audio && audio->is_valid()) {
            pinned_audio_map_[pair.first] = audio;
            LL_MOE_INFO("AudioDataManager::init: 常驻资源加载成功 key={}", pair.first);
        } else {
            LL_MOE_ERROR("AudioDataManager::init: 常驻资源加载失败 key={}", pair.first);
            delete audio;
        }
    }

    LL_MOE_INFO("AudioDataManager::init: 常驻资源初始化完成，共加载 {} 个",
                pinned_audio_map_.size());
}

bool AudioDataManager::load_audio_manifest(const std::string& json_path) {
    auto manifest = parse_audio_manifest(json_path);
    if (!manifest) {
        LL_MOE_ERROR("AudioDataManager::load_audio_manifest: 解析清单失败");
        return false;
    }

    for (auto& [mod, res_data] : manifest->ResourceMap) {
        for (auto& entry : res_data.data) {
            std::string full_path = manifest->BasePath + entry.file_path;

            switch (mod) {
            case _AudioMgrMod::Pinned:
                register_pinned_audio(entry.key, full_path, entry.type, entry.no_pack);
                break;
            case _AudioMgrMod::Lazy:
            case _AudioMgrMod::Manual:
                register_audio(entry.key, full_path, entry.type, entry.no_pack);
                break;
            }
        }
    }

    init();

    LL_MOE_INFO("AudioDataManager::load_audio_manifest: 清单加载完成 '{}'", json_path);
    return true;
}

// 引擎核心接口

AudioBase* AudioDataManager::get_audio_data(AudioKey key) {
    std::lock_guard<std::mutex> lock(map_mutex_);
    AudioBase* result = nullptr;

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
            const auto& entry = reg_it->second;
            std::string key_to_use = entry.no_pack ? "" : unpack_key_;

            AudioBase* audio = nullptr;
            switch (entry.type) {
            case MOE_AudioType::MoeAudioStream: {
                auto* moe = new MoeStreamAudioData(entry.file_path, key_to_use);
                moe->prepare_key();
                audio = moe;
                break;
            }
            case MOE_AudioType::MoeAudioStreamShare: {
                if (!shared_key_ready_) {
                    if (MoeSharedStreamReader::derive_key(
                            entry.file_path.c_str(), key_to_use.c_str(),
                            shared_derived_key_)) {
                        shared_key_ready_ = true;
                        LL_MOE_INFO("AudioDataManager::get_audio_data: 共享密钥已派生");
                    } else {
                        LL_MOE_ERROR("AudioDataManager::get_audio_data: 共享密钥派生失败 {}",
                                    entry.file_path);
                        break;
                    }
                }
                auto* moe = new MoeShareStreamAudioData(entry.file_path);
                moe->set_derived_key(shared_derived_key_);
                audio = moe;
                break;
            }
            case MOE_AudioType::FileStream:
                audio = new FileStreamAudio(entry.file_path);
                break;
            default:
                audio = load_audio_impl(entry.file_path, key_to_use, MOE_AudioFormat::F32);
                break;
            }

            if (audio && audio->is_valid()) {
                audio_map_[key] = audio;
                result = audio;
                LL_MOE_INFO("AudioDataManager::get_audio_data: 懒加载资源成功 key={}", key);
            } else {
                LL_MOE_ERROR("AudioDataManager::get_audio_data: 懒加载资源失败 key={}", key);
                delete audio;
            }
        }
    }

    // 消费预添加回调队列中属于该 key 的回调
    if (result) {
        flush_callbacks(key, result);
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

    // 清理已挂到 AudioBase 上的回调
    AudioBase* audio = get_audio_data(key);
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

Timer* AudioDataManager::get_timer() {
    return &eviction_timer_;
}

// 内部：unpack + decode 核心流程

AudioBase* AudioDataManager::load_audio_impl(const std::string& file_path,
                                             const std::string& unpack_key,
                                             MOE_AudioFormat target_format) {
    unsigned char* encoded_data = nullptr;
    unsigned char* pcm_data = nullptr;
    int encoded_size = 0;
    int pcm_size = 0;
    AudioDecodeInfo info;
    SDL_AudioSpec spec;

    if (!unpack_key.empty()) {
        // 有密钥：先解包再解码
        encoded_data = MoeUnpack::unpack(file_path, encoded_size, unpack_key);
        if (!encoded_data) {
            LL_MOE_ERROR("AudioDataManager::load_audio_impl: 解包失败 {}", file_path);
            return nullptr;
        }

        pcm_data = MOE_Decoder::decode_ex(encoded_data, encoded_size,
                                           pcm_size, info, target_format);
        free(encoded_data);
        encoded_data = nullptr;

        if (!pcm_data) {
            LL_MOE_ERROR("AudioDataManager::load_audio_impl: 解码失败 {}", file_path);
            return nullptr;
        }
    } else {
        // 无密钥：直接从文件解码
        pcm_data = MOE_Decoder::decode_from_file_ex(file_path, pcm_size, info, target_format);
        if (!pcm_data) {
            LL_MOE_ERROR("AudioDataManager::load_audio_impl: 文件解码失败 {}", file_path);
            return nullptr;
        }
    }

    spec.freq = info.sample_rate;
    spec.channels = info.channels;
    spec.format = _to_sdl_format(target_format);

    AudioBase* audio = load_audio_from_raw(AudioKey{}, pcm_data, pcm_size, spec);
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

// 过期策略

void AudioDataManager::evict_inactive_resources() {
    std::lock_guard<std::mutex> lock(map_mutex_);

    for (auto it = audio_map_.begin(); it != audio_map_.end();) {
        if (!is_key_active(it->first)) {
            LL_MOE_INFO("AudioDataManager::evict_inactive_resources: 释放不活跃资源");
            if (engine_) {
                engine_->on_resource_evicting(it->first);
            }
            if (it->second) {
                it->second->free();
                delete it->second;
            }
            it = audio_map_.erase(it);
        } else {
            ++it;
        }
    }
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

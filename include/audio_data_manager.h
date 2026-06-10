#pragma once
#include "audio_types.h"
#include "audio_base.h"
#include "audio_data/pcm_audio_data.h"
#include "timer/Timer.h"
#include "moe_decoder.h"
#include "moe_audio_resource.h"
#include <unordered_map>
#include <mutex>
#include <string>

// 暂时禁用 DLL 导入导出，exe 直接编译不需要
// #ifdef MOE_DATA_DLL_EXPORTS
// #define AUDIO_DATA_API __declspec(dllexport)
// #else
// #define AUDIO_DATA_API __declspec(dllimport)
// #endif
#define AUDIO_DATA_API

class AudioEngine;// 前向声明
                                                                                                                  
class AUDIO_DATA_API AudioDataManager {
public:
    static AudioDataManager* Instance();
    void Free();

    // 注入音频引擎指针，用于查询资源活跃状态
    void set_engine(AudioEngine* engine);

    // 设置全局解包密钥，所有加密资源统一使用
    void set_unpack_key(const std::string& key);

    // 注册普通资源，只记录元数据不加载，首次播放时懒加载
    bool register_audio(AudioKey key, const std::string& file_path,
                        MOE_AudioType type, bool no_pack = false);

    // 注册常驻资源，只记录元数据不加载，调用 init() 时统一加载
    bool register_pinned_audio(AudioKey key, const std::string& file_path,
                               MOE_AudioType type, bool no_pack = false);

    // 初始化：加载所有常驻资源到 pinned_audio_map_
    void init();

    // 从音频资源清单 JSON 加载并注册全部资源
    bool load_audio_manifest(const std::string& json_path);

    // 引擎核心接口，查找顺序：常驻缓存 普通缓存 注册表(懒加载) nullptr
    AudioBase* get_audio_data(AudioKey key);

    // 同步回调 (在 Play 之前预设，Play 时自动带入 channel)
    void add_sync_callback(AudioKey key, int ms, std::function<void()> callback);
    void clear_sync_callbacks(AudioKey key);

    // 将 pending 队列中匹配 key 的回调 flush 到 AudioBase
    void flush_callbacks(AudioKey key, AudioBase* audio);

    // 查询
    bool is_loaded(AudioKey key);
    size_t get_cache_count();

    // 驱动内部计时器 (delta 单位: 毫秒)
    void update(long long delta);

    // 获取计时器指针，供外部定时管理器注册驱动
    Timer* get_timer();

private:
    AudioDataManager();
    ~AudioDataManager();
    AudioDataManager(const AudioDataManager&) = delete;
    AudioDataManager& operator=(const AudioDataManager&) = delete;

    // 加载资源，立即执行解包解码，放入缓存
    bool load_audio(AudioKey key, const std::string& file_path,
                    const std::string& unpack_key);
    bool load_audio(AudioKey key, const std::string& file_path);
    bool load_audio_ex(AudioKey key, const std::string& file_path,
                       const std::string& unpack_key,
                       MOE_AudioFormat target_format);
    bool load_audio_ex(AudioKey key, const std::string& file_path,
                       MOE_AudioFormat target_format);

    // 从裸PCM数据构造AudioBase，内部使用
    AudioBase* load_audio_from_raw(AudioKey key, unsigned char* data,
                                    int size, const SDL_AudioSpec& spec);
    // unpack 加 decode 核心流程
    AudioBase* load_audio_impl(const std::string& file_path,
                                const std::string& unpack_key,
                                MOE_AudioFormat target_format);

    // 常驻资源管理，内部使用
    void pin_audio(AudioKey key);
    void unpin_audio(AudioKey key);


    // 过期策略
    void evict_inactive_resources();
    bool is_key_active(AudioKey key);
    int count_active_resources();

    // 存储
    std::unordered_map<AudioKey, AudioBase*> pinned_audio_map_;
    std::unordered_map<AudioKey, AudioBase*> manual_audio_map_;
    std::unordered_map<AudioKey, AudioBase*> audio_map_;
    std::unordered_map<AudioKey, AudioResourceEntry> registry_;
    std::unordered_map<AudioKey, AudioResourceEntry> pinned_registry_;
    std::mutex map_mutex_;

    AudioEngine* engine_ = nullptr;
    std::string unpack_key_;

    // MoeAudioStreamShare 跨文件共享密钥（首次加载时从文件 salt 派生，后续复用）
    // XChaCha20-Poly1305 密钥固定 32 字节
    unsigned char shared_derived_key_[32];
    bool shared_key_ready_ = false;

    // 预添加回调队列 (Play 前入队，get_audio_data 时消费)
    std::queue<std::pair<AudioKey, _AudioSyncfunc>> pending_sync_callbacks_;
    std::mutex pending_sync_mutex_;

    Timer eviction_timer_;

    static AudioDataManager* instance;
};

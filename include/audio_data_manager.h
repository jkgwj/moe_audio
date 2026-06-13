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

// ========================================================================
// AudioDataManager — 音频资源管理器（单例）
//
// 统一管理工程内所有音频资源，支持资源注册、懒加载、常驻资源预加载、
// 多级缓存查找、加密资源解包解码、同步回调队列、资源过期淘汰等能力。
// 资源区分普通懒加载资源与常驻资源，内置全局解包密钥与跨文件共享密钥，
// 提供 JSON 清单批量注册接口，依靠内部计时器驱动资源淘汰与定时逻辑。
// 查找优先级：常驻缓存 → 普通缓存 → 注册表懒加载 → 空指针。
// ========================================================================
class AUDIO_DATA_API AudioDataManager {
public:
    /**
     * @brief 获取音频资源管理器单例实例
     * @return 全局单例指针
     */
    static AudioDataManager* Instance();

    /**
     * @brief 释放单例及内部所有资源
     */
    void Free();

    /**
     * @brief 注入音频引擎实例指针，用于查询资源活跃状态
     * @param engine 音频引擎对象指针
     */
    void set_engine(AudioEngine* engine);

    /**
     * @brief 设置全局解包密钥，所有加密音频资源统一使用该密钥
     * @param key 解包密钥字符串
     */
    void set_unpack_key(const std::string& key);

    /**
     * @brief 注册普通音频资源，仅记录元数据，首次播放时执行懒加载
     * @param key 音频资源唯一标识
     * @param file_path 音频文件路径
     * @param type 音频资源类型
     * @param no_pack 是否为非打包原始文件
     * @return 注册成功返回 true，失败返回 false
     */
    bool register_audio(AudioKey key, const std::string& file_path,
        MOE_AudioType type, bool no_pack = false);

    /**
     * @brief 注册常驻音频资源，仅记录元数据，调用 init() 时统一加载至内存
     * @param key 音频资源唯一标识
     * @param file_path 音频文件路径
     * @param type 音频资源类型
     * @param no_pack 是否为非打包原始文件
     * @return 注册成功返回 true，失败返回 false
     */
    bool register_pinned_audio(AudioKey key, const std::string& file_path,
        MOE_AudioType type, bool no_pack = false);

    /**
     * @brief 管理器初始化，批量加载所有已注册的常驻音频资源
     */
    void init();

    /**
     * @brief 从 JSON 资源清单文件批量读取并注册所有音频资源
     * @param json_path 清单文件路径
     * @return 加载并注册成功返回 true，失败返回 false
     */
    bool load_audio_manifest(const std::string& json_path);

    /**
     * @brief 音频资源核心查找接口，按优先级多级检索并懒加载资源
     * @param key 音频资源唯一标识
     * @return 音频数据基类指针，未找到/加载失败返回 nullptr
     */
    AudioBase* get_audio_data(AudioKey key);

    /**
     * @brief 为指定音频资源添加播放同步回调，播放时自动绑定至对应通道
     * @param key 音频资源唯一标识
     * @param ms 回调触发延时(毫秒)
     * @param callback 回调执行函数
     */
    void add_sync_callback(AudioKey key, int ms, std::function<void()> callback);

    /**
     * @brief 清空指定音频资源下所有待执行的同步回调
     * @param key 音频资源唯一标识
     */
    void clear_sync_callbacks(AudioKey key);

    /**
     * @brief 将等待队列中匹配标识的回调，刷入对应音频数据对象
     * @param key 音频资源唯一标识
     * @param audio 目标音频数据对象指针
     */
    void flush_callbacks(AudioKey key, AudioBase* audio);

    /**
     * @brief 查询指定音频资源是否已完成加载并存在于缓存中
     * @param key 音频资源唯一标识
     * @return 已加载返回 true，未加载返回 false
     */
    bool is_loaded(AudioKey key);

    /**
     * @brief 获取当前缓存中音频资源总数量
     * @return 缓存资源个数
     */
    size_t get_cache_count();

    /**
     * @brief 驱动内部计时器与定时逻辑
     * @param delta 帧间隔时间，单位毫秒
     */
    void update(long long delta);

    /**
     * @brief 获取内部计时器指针，供外部定时管理器统一注册驱动
     * @return 计时器对象指针
     */
    Timer* get_timer();

private:
    /**
     * @brief 私有默认构造，单例模式禁止外部实例化
     */
    AudioDataManager();

    /**
     * @brief 私有析构，单例模式禁止外部销毁
     */
    ~AudioDataManager();

    /**
     * @brief 禁用拷贝构造
     */
    AudioDataManager(const AudioDataManager&) = delete;

    /**
     * @brief 禁用赋值运算符重载
     */
    AudioDataManager& operator=(const AudioDataManager&) = delete;

    /**
     * @brief 加载音频资源，执行解包、解码并放入缓存
     * @param key 音频资源唯一标识
     * @param file_path 音频文件路径
     * @param unpack_key 资源解包密钥
     * @return 加载成功返回 true，失败返回 false
     */
    bool load_audio(AudioKey key, const std::string& file_path,
        const std::string& unpack_key);

    /**
     * @brief 加载音频资源（使用全局默认解包密钥）
     * @param key 音频资源唯一标识
     * @param file_path 音频文件路径
     * @return 加载成功返回 true，失败返回 false
     */
    bool load_audio(AudioKey key, const std::string& file_path);

    /**
     * @brief 加载音频资源并指定目标输出格式（扩展接口）
     * @param key 音频资源唯一标识
     * @param file_path 音频文件路径
     * @param unpack_key 资源解包密钥
     * @param target_format 目标音频输出格式
     * @return 加载成功返回 true，失败返回 false
     */
    bool load_audio_ex(AudioKey key, const std::string& file_path,
        const std::string& unpack_key,
        MOE_AudioFormat target_format);

    /**
     * @brief 加载音频资源并指定目标输出格式（使用全局默认解包密钥）
     * @param key 音频资源唯一标识
     * @param file_path 音频文件路径
     * @param target_format 目标音频输出格式
     * @return 加载成功返回 true，失败返回 false
     */
    bool load_audio_ex(AudioKey key, const std::string& file_path,
        MOE_AudioFormat target_format);

    /**
     * @brief 从原始PCM内存数据构造音频对象，内部工具接口
     * @param key 音频资源唯一标识
     * @param data PCM原始数据指针
     * @param size 数据总字节大小
     * @param spec 音频格式规格
     * @return 音频数据基类指针，构造失败返回 nullptr
     */
    AudioBase* load_audio_from_raw(AudioKey key, unsigned char* data,
        int size, const SDL_AudioSpec& spec);

    /**
     * @brief 音频加载核心流程：解包 + 解码
     * @param file_path 音频文件路径
     * @param unpack_key 解包密钥
     * @param target_format 目标音频输出格式
     * @return 音频数据基类指针，加载失败返回 nullptr
     */
    AudioBase* load_audio_impl(const std::string& file_path,
        const std::string& unpack_key,
        MOE_AudioFormat target_format);

    /**
     * @brief 将指定资源标记为常驻资源
     * @param key 音频资源唯一标识
     */
    void pin_audio(AudioKey key);

    /**
     * @brief 取消指定资源的常驻标记
     * @param key 音频资源唯一标识
     */
    void unpin_audio(AudioKey key);

    /**
     * @brief 执行缓存淘汰策略，清理长时间未使用的非活跃资源
     */
    void evict_inactive_resources();

    /**
     * @brief 判断指定音频资源当前是否处于活跃播放状态
     * @param key 音频资源唯一标识
     * @return 活跃返回 true，空闲返回 false
     */
    bool is_key_active(AudioKey key);

    /**
     * @brief 统计当前所有处于活跃状态的音频资源数量
     * @return 活跃资源总数
     */
    int count_active_resources();

    std::unordered_map<AudioKey, AudioBase*> pinned_audio_map_;    // 常驻音频资源缓存表
    std::unordered_map<AudioKey, AudioBase*> manual_audio_map_;    // 手动加载音频资源缓存表
    std::unordered_map<AudioKey, AudioBase*> audio_map_;           // 普通音频资源缓存表
    std::unordered_map<AudioKey, AudioResourceEntry> registry_;    // 普通资源元数据注册表
    std::unordered_map<AudioKey, AudioResourceEntry> pinned_registry_; // 常驻资源元数据注册表
    std::mutex map_mutex_;                                         // 资源表访问互斥锁

    AudioEngine* engine_ = nullptr;                                // 关联的音频引擎实例
    std::string unpack_key_;                                       // 全局默认解包密钥

    unsigned char shared_derived_key_[32];                          // 跨文件共享派生密钥（XChaCha20-Poly1305，固定32字节）
    bool shared_key_ready_ = false;                                // 共享密钥是否已完成派生

    std::queue<std::pair<AudioKey, _AudioSyncfunc>> pending_sync_callbacks_; // 待消费同步回调队列
    std::mutex pending_sync_mutex_;                                // 回调队列访问互斥锁

    Timer eviction_timer_;                                         // 资源淘汰逻辑计时器
};
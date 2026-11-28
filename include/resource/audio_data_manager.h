/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "core/audio_types.h"
#include "data/audio_base.h"
#include "data/sources/pcm_audio_data.h"
#include "timer/Timer.h"
#include "resource/detail/moe_decoder.h"
#include "resource/moe_audio_resource.h"
#include <unordered_map>
#include <mutex>
#include <atomic>
#include <memory>
#include <string>

// 暂时禁用 DLL 导入导出，exe 直接编译不需要
// #ifdef MOE_DATA_DLL_EXPORTS
// #define AUDIO_DATA_API __declspec(dllexport)
// #else
// #define AUDIO_DATA_API __declspec(dllimport)
// #endif
#define AUDIO_DATA_API

class AudioEngine;  ///< 前向声明

// ========================================================================
// AudioDataManager — 音频资源管理器（单例）
//
// 统一管理工程内所有音频资源，支持资源注册、懒加载、常驻资源预加载、
// 多级缓存查找、加密资源解包解码、同步回调队列、资源过期淘汰等能力。
// 资源区分普通懒加载资源与常驻资源，持有全局解包口令（传给封包
// provider），提供 JSON 清单批量注册接口，依靠内部计时器驱动资源
// 淘汰与定时逻辑。查找优先级：常驻缓存 → 普通缓存 → 注册表懒加载 → 空指针。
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
     * @brief 预解析的注册表数据（尚未应用到任何资源表）
     */
    struct PreparedRegistry {
        AudioResourceOut manifest;   ///< 已解析的清单内容
    };

    /**
     * @brief 解析并校验清单，不修改任何资源状态
     * @param json_path 清单文件路径
     * @param out 输出：预解析结果；失败时不写入
     * @return 解析成功返回 true
     */
    bool PrepareRegistry(const std::string& json_path, PreparedRegistry& out);

    /**
     * @brief 应用预解析清单：整体替换注册表与缓存，并按目标采样率加载常驻资源
     *
     * 旧资源只解除引用（不调用 free），由协同所有权在最后一个持有者释放时析构；
     * 同时清空待处理同步回调并通知引擎失效音频缓存。
     * @param prepared 预解析结果（所有权移交）
     * @param sample_rate 目标输出采样率(Hz)，0 = 按源率加载
     * @return 应用成功返回 true
     */
    bool CommitRegistry(PreparedRegistry&& prepared, int sample_rate);

    /**
     * @brief 解析并立即应用清单（PrepareRegistry + CommitRegistry）
     * @param json_path 清单文件路径
     * @param sample_rate 目标输出采样率(Hz)，0 = 按源率加载
     * @return 成功返回 true
     */
    bool ReloadRegistry(const std::string& json_path, int sample_rate);

    /**
     * @brief 注册普通音频资源，仅记录元数据，首次播放时执行懒加载
     * @param key 音频资源唯一标识
     * @param file_path 音频文件路径
     * @param type 音频资源类型
     * @param pack_format 封包格式标识（PackRegistry 的 format_id），空=原始文件
     * @return 注册成功返回 true，失败返回 false
     */
    bool register_audio(AudioKey key, const std::string& file_path,
        MOE_AudioType type, const std::string& pack_format = "");

    /**
     * @brief 注册常驻音频资源，仅记录元数据，调用 init() 时统一加载至内存
     * @param key 音频资源唯一标识
     * @param file_path 音频文件路径
     * @param type 音频资源类型
     * @param pack_format 封包格式标识（PackRegistry 的 format_id），空=原始文件
     * @return 注册成功返回 true，失败返回 false
     */
    bool register_pinned_audio(AudioKey key, const std::string& file_path,
        MOE_AudioType type, const std::string& pack_format = "");

    /**
     * @brief 按当前常驻注册表重建常驻缓存（整体替换，不保留已删除的旧键）
     * @param sample_rate 目标输出采样率(Hz)，0 = 按源率加载（不重采样）
     */
    void init(int sample_rate = 0);

    /**
     * @brief 从 JSON 资源清单加载注册表（整体替换现有注册表与缓存）
     * @param json_path 清单文件路径
     * @param sample_rate 目标输出采样率(Hz)，0 = 按源率加载（不重采样）
     * @return 解析并应用成功返回 true；解析失败时现有状态不变
     */
    bool load_audio_manifest(const std::string& json_path, int sample_rate = 0);

    /**
     * @brief 音频资源核心查找接口，按优先级多级检索并懒加载资源
     * @param key 音频资源唯一标识
     * @param sample_rate 目标输出采样率(Hz)，仅在懒加载分支生效，0 = 按源率加载
     * @return 音频数据的共享所有权引用，未找到/加载失败返回空引用。
     *         调用方持有期间对象保证存活；map 锁内幂等（并发查找返回同一对象）
     */
    std::shared_ptr<AudioBase> get_audio_data(AudioKey key, int sample_rate = 0);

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
     * @brief 驱动内部淘汰计时器（仅允许固定单线程调用，与 Timer 的约定一致）
     * @param delta 距上次调用的时间，单位毫秒
     */
    void update(long long delta);

    /**
     * @brief 设置并启用淘汰计时器：设定 60s 间隔与到期回调，并清除残留到期标志
     *        模块 Init（含 Free 后再次 Init）时调用；构造函数也会调用
     */
    void arm_eviction_timer();

    /**
     * @brief 消费到期标志并执行淘汰；无到期时立即返回
     * @note 【命令线程】调用，是资源淘汰的唯一执行者。
     */
    void poll_eviction();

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
     * @param pack_format 封包格式标识，空=按原始文件解码
     * @return 加载成功返回 true，失败返回 false
     */
    bool load_audio(AudioKey key, const std::string& file_path,
        const std::string& pack_format = "");

    /**
     * @brief 加载音频资源并指定目标输出格式（扩展接口）
     * @param key 音频资源唯一标识
     * @param file_path 音频文件路径
     * @param pack_format 封包格式标识，空=按原始文件解码
     * @param target_format 目标音频输出格式
     * @return 加载成功返回 true，失败返回 false
     */
    bool load_audio_ex(AudioKey key, const std::string& file_path,
        const std::string& pack_format,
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
     * @brief 音频加载核心流程：按封包格式解包 + 解码
     * @param file_path 音频文件路径
     * @param pack_format 封包格式标识，空=按原始文件解码
     * @param credential 封包口令（pack_format 为空时忽略）
     * @param target_format 目标音频输出格式
     * @param sample_rate 目标输出采样率(Hz)，0 = 按源率加载（不重采样）
     * @return 音频数据基类指针，加载失败返回 nullptr
     */
    AudioBase* load_audio_impl(const std::string& file_path,
        const std::string& pack_format,
        const std::string& credential,
        MOE_AudioFormat target_format,
        int sample_rate = 0);

    /**
     * @brief 按注册条目创建对应的音频数据源对象
     * FileStream → FileStreamAudio；PackagedStream → PackRegistry 查找
     * provider 后构造 PackagedStreamAudioData；其余类型走 load_audio_impl
     * @param entry 资源注册条目
     * @param sample_rate 目标输出采样率(Hz)，0 = 按源率加载（不重采样）
     * @return 音频数据基类指针，格式未注册/加载失败返回 nullptr
     */
    AudioBase* create_audio_source(const AudioResourceEntry& entry,
        int sample_rate = 0);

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
     * @note 【命令线程】调用（由 poll_eviction 触发）。锁内只做活跃判定、收集与表删除，
     *       对象析构在锁外的命令线程发生；引擎缓存引用由锁外的
     *       on_resource_evicting 清理，淘汰流程不触碰通道字段。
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

    // 资源对象由两级缓存以 shared_ptr 共享所有权；通道/引擎缓存为协同持有者，
    // 任何一方释放仅减引用，对象存活由最后的持有者保证（淘汰不存在用后即毁）
    std::unordered_map<AudioKey, std::shared_ptr<AudioBase>> pinned_audio_map_;  // 常驻音频资源缓存表
    std::unordered_map<AudioKey, AudioBase*> manual_audio_map_;    // 手动加载音频资源缓存表
    std::unordered_map<AudioKey, std::shared_ptr<AudioBase>> audio_map_;         // 普通音频资源缓存表
    std::unordered_map<AudioKey, AudioResourceEntry> registry_;    // 普通资源元数据注册表
    std::unordered_map<AudioKey, AudioResourceEntry> pinned_registry_; // 常驻资源元数据注册表
    std::mutex map_mutex_;                                         // 资源表访问互斥锁
    std::atomic<bool> evict_due_{ false };                         // 淘汰到期标志（update 线程置位，命令线程消费）

    AudioEngine* engine_ = nullptr;                                // 关联的音频引擎实例
    std::string unpack_key_;                                       // 全局默认解包口令（传给 provider）

    std::queue<std::pair<AudioKey, _AudioSyncfunc>> pending_sync_callbacks_; // 待消费同步回调队列
    std::mutex pending_sync_mutex_;                                // 回调队列访问互斥锁

    Timer eviction_timer_;                                         // 资源淘汰逻辑计时器
};
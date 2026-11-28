/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "core/audio_types.h"
#include "core/audio_config.h"
#include "engine/audio_channel.h"
#include "data/audio_base.h"
#include "engine/audio_effect.h"
#include "engine/effect_chain.h"
#include <SDL3/SDL_audio.h>
#include <array>
#include <vector>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <unordered_map>
#include <functional>
#include <memory>

// 前向声明
class AudioDataManager;

// ========================================================================
// AudioEngine — 音频引擎核心类
//
// 基于 SDL3 多音频流模型实现，固定支持 32 路独立播放通道，每路通道
// 绑定独立的 SDL_AudioStream，实现多路声音并发播放。
// 内部架构：
// 1. 独立命令处理线程：所有播放/暂停/音量等指令进入队列异步执行，避免阻塞主线程；
// 2. SDL 音频回调：负责音频数据读取、单通道音效处理、硬件混音前全局后处理；
// 3. 资源联动：与 AudioDataManager 配合完成音频资源加载、缓存、淘汰清理；
// 4. 音效系统：区分「单通道前置音效」与「全局混音后音效」，支持动态增删音效；
// 5. 辅助能力：播放淡出、定时同步回调、播放状态查询、位置/时长统计等。
//
// 线程标签（全库统一）：
//   【音频线程】SDL 音频回调线程；【命令线程】引擎命令处理线程；
//   【填充线程】流式预取的读取线程；【非音频线程】除音频线程外的任意线程；
//   【任意线程】无线程限制；【调用方持锁：<锁名>】调用方必须已持有指定锁。
//
// 使用约定：上层业务通过 audio_api.h 聚合头引入；C/C++ 接口层见
// moe_audio.h / moe_audio_c.h，勿直接依赖本类的内部实现细节。
// ========================================================================
class AudioEngine {
public:
    /**
     * @brief 获取音频引擎全局单例实例
     * @return 音频引擎单例指针
     */
    static AudioEngine* Instance();

    /**
     * @brief 注入音频数据管理器，建立资源依赖关系
     * @param manager 音频资源管理器实例指针
     */
    void set_data_manager(AudioDataManager* manager);

    /**
     * @brief 资源淘汰回调接口
     * 由 AudioDataManager 在回收音频资源前调用，用于清理引擎内残留资源指针
     * @param key 待回收音频资源唯一标识
     */
    void on_resource_evicting(AudioKey key);

    /**
     * @brief 自动分配空闲通道播放音频（异步命令）
     * @param key 音频资源唯一标识
     */
    void Play(AudioKey key);

    /**
     * @brief 在指定通道播放音频（同步执行）
     * @param key 音频资源唯一标识
     * @param channel 目标播放通道编号，范围 0..31
     */
    void Play(AudioKey key, int channel);

    /**
     * @brief 扩展播放接口：指定通道 + 自定义循环次数
     * @param key 音频资源唯一标识
     * @param channel 目标播放通道编号
     * @param loop_count 循环播放次数
     */
    void Play_ex(AudioKey key, int channel, int loop_count);

    /**
     * @brief 扩展播放接口：自动分配通道 + 自定义循环次数
     * @param key 音频资源唯一标识
     * @param loop_count 循环播放次数
     */
    void Play_ex(AudioKey key, int loop_count);

    /**
     * @brief 停止该键当前匹配到的第一个播放通道（异步命令）
     * @param key 音频资源唯一标识
     * @note 同一键可能同时存在于多个通道，本接口只停止最先找到的一个；
     *       需要停止全部通道时请按通道号逐个调用 StopChannel()。
     */
    void Stop(AudioKey key);

    /**
     * @brief 停止指定通道的音频播放
     * @param channel 目标通道编号
     */
    void StopChannel(int channel);

    /**
     * @brief 跳转播放位置（key 维度，异步命令）
     *        仅对 Playing/Paused 通道生效；Stoped/Completed/Error 为 no-op。
     *        副作用：取消一次性效果（淡入/淡出）、清定时同步回调、保留结束回调。
     *        流式源 seek 可能因填充线程慢而超时（防御性 500ms）：超时后不回滚，
     *        最终可能生效，以 get_position 为准；超过 MoeAudioCfg::PREFETCH_SEEK_STUCK_MS
     *        （默认 2s）后通道转 Error。
     * @param key 音频资源唯一标识
     * @param ms 目标时间（毫秒），越界 clamp 到 [0, 总时长]
     */
    void seek(AudioKey key, int64_t ms);

    /**
     * @brief 跳转播放位置（通道维度，异步命令），语义同 seek
     * @param channel 目标通道编号
     * @param ms 目标时间（毫秒）
     */
    void seek_channel(int channel, int64_t ms);

    /**
     * @brief 根据音频标识切换暂停状态（旧 toggle 语义，异步命令）
     * @param key 音频资源唯一标识
     * @note 执行时按通道当前状态翻转；需要幂等暂停/恢复请使用 SetPaused()。
     */
    void Paused(AudioKey key);

    /**
     * @brief 暂停指定通道的音频播放
     * @param channel 目标通道编号
     */
    void PauseChannel(int channel);

    /**
     * @brief 清空指定通道所有状态、资源与回调
     * @param id 目标通道编号
     */
    void clear_channel(int id);

    /**
     * @brief 设置指定音频资源的暂停状态（幂等，异步命令）
     *
     * 执行时通道已处于目标状态则不动作——连续快速提交两条相同命令
     * 不会产生状态反转（区别于 Paused() 的 toggle 语义）。
     * @param key 音频资源唯一标识
     * @param paused true 暂停，false 恢复播放
     */
    void SetPaused(AudioKey key, bool paused);

    /**
     * @brief 设置指定通道的暂停状态（幂等，同步执行）
     * @param channel 目标通道编号
     * @param paused true 暂停，false 恢复播放
     */
    void SetChannelPaused(int channel, bool paused);

    /**
     * @brief 查询指定音频资源的当前播放状态
     * @param key 音频资源唯一标识
     * @return 音频状态枚举(播放/暂停/停止等)
     */
    MOE_AudioState get_state(AudioKey key);

    /**
     * @brief 查询指定通道的当前播放状态
     * @param channel 目标通道编号
     * @return 音频状态枚举(播放/暂停/停止等)
     */
    MOE_AudioState get_channel_state(int channel);

    /**
     * @brief 设置指定音频资源的播放音量
     * @param key 音频资源唯一标识
     * @param dst 目标音量系数，取值范围 0.0 ~ 1.0
     */
    void set_volume(AudioKey key, float dst);

    /**
     * @brief 设置指定通道的播放音量
     * @param channel 目标通道编号
     * @param dst 目标音量系数，取值范围 0.0 ~ 1.0
     */
    void set_channel_volume(int channel, float dst);

    /**
     * @brief 获取指定音频资源的当前音量
     * @param key 音频资源唯一标识
     * @return 当前音量系数
     */
    float get_volume(AudioKey key);

    /**
     * @brief 获取指定通道的当前音量
     * @param channel 目标通道编号
     * @return 当前音量系数
     */
    float get_channel_volume(int channel);


    /**
     * @brief 设置指定音频资源的循环播放次数
     * @param key 音频资源唯一标识
     * @param loop_count 目标循环次数
     */
    void set_loop_count(AudioKey key, int loop_count);

    /**
     * @brief 获取指定音频资源的循环播放次数
     * @param key 音频资源唯一标识
     * @return 当前设置的循环次数
     */
    int get_loop_count(AudioKey key);

    /**
     * @brief 获取指定通道的循环播放次数
     * @param channel 目标通道编号
     * @return 当前设置的循环次数
     */
    int get_channel_loop_count(int channel);

    /**
     * @brief 根据资源标识获取对应的音频数据对象
     * @param key 音频资源唯一标识
     * @return 音频数据的共享所有权引用，未找到返回空引用
     */
    std::shared_ptr<AudioBase> get_data(AudioKey key);

    /**
     * @brief 根据资源标识获取当前所在播放通道编号
     * @param key 音频资源唯一标识
     * @return 通道编号，无对应通道返回 -1
     */
    int get_channel(AudioKey key);

    /**
     * @brief 根据通道编号获取绑定的音频资源标识
     * @param channel 目标通道编号
     * @return 音频资源标识
     */
    AudioKey get_key(int channel);

    /**
     * @brief 获取指定音频资源的当前播放帧位置
     * @param key 音频资源唯一标识
     * @return 当前读取帧索引
     */
    uint64_t get_position(AudioKey key);

    /**
     * @brief 获取指定通道的当前播放帧位置
     * @param channel 目标通道编号
     * @return 当前读取帧索引
     */
    uint64_t get_channel_position(int channel);

    /**
     * @brief 获取指定音频资源当前轮内的播放位置(毫秒)
     *
     * 取自 read_position 原子快照，按设备采样率换算：
     *   - seek 后跳到目标位置；
     *   - 循环播放时随轮次回绕；
     *   - 与 get_time_ms 不同：后者是自 Play 起的累计时长，
     *     seek 不跳、loop 不回绕。
     * 无锁；key 维度需先查通道，seek 期间可能短暂等待。
     * @param key 音频资源唯一标识
     * @return 当前轮内播放位置(毫秒)；无播放/设备未就绪返回 0
     */
    int64_t get_position_ms(AudioKey key);

    /**
     * @brief 获取指定通道当前轮内的播放位置(毫秒)
     *
     * 语义同 get_position_ms；通道维度为纯原子读，无锁，
     * 适合 UI 高频查询。
     * @param channel 目标通道编号
     * @return 当前轮内播放位置(毫秒)；无播放/设备未就绪返回 0
     */
    int64_t get_channel_position_ms(int channel);

    /**
     * @brief 获取指定音频资源已播放时长(毫秒)
     * @param key 音频资源唯一标识
     * @return 已播放毫秒数
     */
    int get_time_ms(AudioKey key);

    /**
     * @brief 获取指定通道已播放时长(毫秒)
     * @param channel 目标通道编号
     * @return 已播放毫秒数
     */
    int get_channel_time_ms(int channel);

    /**
     * @brief 获取指定音频资源总时长(毫秒)
     * @param key 音频资源唯一标识
     * @return 音频总毫秒数
     */
    int get_duration_ms(AudioKey key);

    /**
     * @brief 获取指定通道绑定音频的总时长(毫秒)
     * @param channel 目标通道编号
     * @return 音频总毫秒数
     */
    int get_channel_duration_ms(int channel);

    /**
     * @brief 获取音频设备的实际播放采样率
     *
     * 资源在加载/打开时已重采样到该率，因此它也是所有通道的实际
     * 播放采样率。设备格式由引擎启动时确定，硬重启后更新。
     * @return 设备采样率(Hz)，设备未初始化时返回 0
     */
    int get_sample_rate() const { return device_freq_.load(); }


    /**
     * @brief 判断指定音频资源是否正在播放
     * @param key 音频资源唯一标识
     * @return 正在播放返回 true，暂停/停止返回 false
     */
    bool is_playing(AudioKey key);

    /**
     * @brief 判断指定通道是否正在播放
     * @param channel 目标通道编号
     * @return 正在播放返回 true，暂停/停止返回 false
     */
    bool is_channel_playing(int channel);

    /**
     * @brief 释放音频引擎所有资源、停止线程与音频设备
     */
    void Free();

    /**
     * @brief 挂起整个引擎的音频输出（系统级，幂等）
     *
     * 暂停音频设备：所有通道状态原样保留、时间冻结，恢复后从冻结点
     * 无缝继续。挂起期间新的播放命令照常入队执行（无声执行），恢复后出声。
     * 用于操作系统生命周期（Android onPause / 音频焦点丢失）。
     * 可从任意线程调用，禁止在同步回调/postmix（音频线程）内调用。
     */
    void Suspend();

    /**
     * @brief 恢复引擎音频输出（幂等）：有通道在播才唤醒设备
     */
    void Resume();

    /**
     * @brief 查询引擎是否处于挂起状态
     */
    bool IsSuspended() const { return device_suspended_.load(); }

    /**
     * @brief 查询引擎命令线程与设备是否处于运行状态
     * @return 运行中返回 true；Free/启动失败/硬重启失败后为 false
     */
    bool IsRunning() const { return is_running_.load(); }

    /**
     * @brief 查询当前线程是否为【音频线程】
     * @return 是音频线程返回 true（音频线程未启动时恒为 false）
     * @note 供 C 接口的线程检查使用：在【音频线程】内调用设备级或生命周期
     *       操作会破坏实时性（SDL 设备函数内部取设备锁，构成优先级反转入口）
     */
    bool IsAudioThread() const;


    // ======== 资源重载 / 生命周期控制 ========

    /**
     * @brief 重置全部运行期播放状态，保留音频设备与命令线程
     *
     * 以阻塞命令方式提交到命令线程执行：停止并清空全部通道、引擎音频缓存、
     * 通道与全局音效链、postmix 回调。命令按队列顺序与播放指令串行；
     * 执行期间 Play_ex 不再取资源或挂通道。
     * @return 成功返回 true；引擎未运行、或在【音频线程】/【命令线程】内调用返回 false
     */
    bool Reset();

    /**
     * @brief 拆除并重建音频设备与命令线程
     *
     * 先完整拆除（停线程、关设备、清通道/缓存/音效），再重新打开设备并启动
     * 命令线程。失败时引擎处于完全停止状态（无线程/设备、不持有资源引用），
     * 可通过 Start()（MoeAudio::Init 会调用）重试。
     * @return 成功返回 true；设备打开失败或线程自检拒绝返回 false
     */
    bool Restart();

    /**
     * @brief 清空引擎侧音频缓存并推进资源代际
     *
     * 资源管理器重注册后调用，使旧资源不再被引擎缓存命中；在途懒加载
     * 即使晚到也不会把旧对象回填（写入前复核代际）。
     */
    void ClearAudioCache();

    /**
     * @brief 查询是否处于资源重载窗口
     * @return 重载窗口内返回 true
     */
    bool IsReloading() const { return reload_depth_.load() > 0; }

    /**
     * @brief 资源重载作用域：构造时进入，析构时退出
     *
     * 窗口内 Play_ex 拒绝取资源与挂通道。可嵌套（内部使用计数），
     * 供 MoeAudio 跨“引擎重置 + 注册表替换”两段保持窗口。
     */
    class ScopedReload {
    public:
        explicit ScopedReload(AudioEngine& engine);
        ~ScopedReload();
        ScopedReload(const ScopedReload&) = delete;
        ScopedReload& operator=(const ScopedReload&) = delete;
    private:
        AudioEngine& engine_;
    };


    /**
     * @brief 为指定音频资源所在通道添加音效
     * 资源未播放时仅打印警告并丢弃该音效
     * @param key 音频资源唯一标识
     * @param effect 音效对象独占指针
     * @return 音效已提交返回 true；音效操作队列满（背压超时）返回 false
     */
    bool add_effect(AudioKey key, std::unique_ptr<AudioEffect> effect);

    /**
     * @brief 清空指定音频资源所在通道的所有音效
     * @param key 音频资源唯一标识
     */
    void clear_effects(AudioKey key);

    /**
     * @brief 直接为指定通道添加音效
     * 通道未播放时保留音效，下次播放自动生效
     * @param channel 目标通道编号
     * @param effect 音效对象独占指针
     * @return 音效已提交返回 true；音效操作队列满（背压超时）返回 false
     */
    bool add_effect_to_channel(int channel, std::unique_ptr<AudioEffect> effect);

    /**
     * @brief 清空指定通道的所有音效
     * @param channel 目标通道编号
     */
    void clear_channel_effects(int channel);

    /**
     * @brief 音频淡出：渐变降低音量，完成后自动停止通道
     * @param key 音频资源唯一标识
     * @param duration_ms 淡出过渡时长，单位毫秒，默认 500ms
     * @return 淡出音效已提交返回 true；音效操作队列满（背压超时）返回 false
     */
    bool fade_out(AudioKey key, int duration_ms = MoeAudioCfg::DEFAULT_FADE_MS);

    /**
     * @brief 指定通道执行音频淡出，完成后自动停止通道
     * @param channel 目标通道编号
     * @param duration_ms 淡出过渡时长，单位毫秒，默认 500ms
     * @return 淡出音效已提交返回 true；音效操作队列满（背压超时）返回 false
     */
    bool fade_out_channel(int channel, int duration_ms = MoeAudioCfg::DEFAULT_FADE_MS);

    /**
     * @brief 添加全局混音后音效（所有通道混音完成后统一处理）
     * @param effect 音效对象独占指针
     * @return 音效已提交返回 true；音效操作队列满（背压超时）返回 false
     */
    bool add_global_effect(std::unique_ptr<AudioEffect> effect);

    /**
     * @brief 清空所有全局混音后音效
     */
    void clear_global_effects();


    /**
     * @brief 混音后回调函数类型
     * 在 SDL 完成多通道混音、输出至硬件前触发；缓冲区为 F32 交织格式，支持原地修改
     * @param buffer 混音后音频缓冲区
     * @param frames 音频帧数
     * @param channels 总声道数
     * @param sample_rate 采样率
     */
    using PostMixCallback = std::function<void(float* buffer, int frames,
        int channels, int sample_rate)>;

    /**
     * @brief 设置全局混音后回调
     * @param callback 回调函数实例
     */
    void set_postmix_callback(PostMixCallback callback);

    /**
     * @brief 清空全局混音后回调
     */
    void clear_postmix_callback();


    /**
     * @brief 命令执行结果回调类型
     * @param error_code 错误码，0 表示执行成功
     * @param result 命令执行文本结果
     */
    using CommandCallback = std::function<void(int error_code, const std::string& result)>;

#ifdef AUDIO_ENABLE_COMMAND
    /**
     * @brief 执行字符串格式音频命令
     * @param cmd 命令字符串
     * @param on_result 执行结果回调，可为空
     */
    void execute_command(const std::string& cmd, CommandCallback on_result = nullptr);
#else
    /**
     * 命令系统已禁用，接口空实现
     */
    void execute_command(const std::string&, CommandCallback = nullptr) {}
#endif

private:
    friend class MoeAudio;   ///< 模块入口需要调用 Start() 完成初始化/恢复

    /**
     * @brief 命令完成通知：由等待方持有，命令线程填写结果后唤醒
     */
    struct CommandCompletion {
        std::mutex mutex;                 ///< 结果写入与等待互斥
        std::condition_variable cv;       ///< 完成唤醒
        bool done = false;                ///< 命令是否已结束（成功或放弃）
        bool ok = false;                  ///< 命令执行结果
    };

    /**
     * @brief 私有构造函数，单例模式禁止外部实例化
     */
    AudioEngine();

    /**
     * @brief 私有析构函数，单例模式禁止外部销毁
     */
    ~AudioEngine();


    /**
     * @brief 音频命令枚举类型
     */
    enum class CommandType {
        PLAY,        // 播放指令
        STOP,        // 停止指令
        PAUSE,       // 暂停指令
        SET_VOLUME,  // 设置音量指令
        SET_LOOP,    // 设置循环次数指令
        SEEK,        // 跳转播放位置指令
        RESET        // 重置全部运行期播放状态（热更新前使用）
    };

    /**
     * @brief 音频命令结构体，存储单条指令完整参数
     */
    struct Command {
        CommandType type;        // 命令类型
        AudioKey key;            // 关联音频资源标识
        int channel;             // 目标通道编号（-1 = 按 key 定位）
        int loop_count;          // 循环次数参数
        float volume;            // 音量参数
        int pause_action;        // PAUSE 命令的期望动作：-1=toggle(旧语义) 0=恢复 1=暂停
        int64_t seek_ms = 0;     // SEEK 命令的目标时间（毫秒；ms→帧在命令线程按源采样率换算）
        // RESET 的完成通知；其余命令为空。等待方持有；命令被丢弃时置 failed 并唤醒
        std::shared_ptr<CommandCompletion> completion;
    };


    /**
     * @brief 命令处理线程主函数
     * 循环监听命令队列，异步处理所有音频指令
     */
    void command_processor();

    /**
     * @brief 解析并执行单条音频命令
     * @param cmd 待执行命令结构体
     */
    void process_command(const Command& cmd);

    /**
     * @brief 向命令队列提交指令，线程安全
     * @param cmd 待入队命令结构体
     */
    void submit_command(const Command& cmd);


    /**
     * @brief 启动引擎：先打开设备与预创建音频流，成功后再启动命令线程（幂等）
     * @return 启动成功返回 true；设备打开失败返回 false（成员状态已完整复位）
     * @note 由构造函数、Restart() 与 MoeAudio::Init 调用；内部持 control_mutex_
     */
    bool Start();

    /**
     * @brief Start() 的持锁版本，调用方必须已持有 control_mutex_
     * @return 启动成功返回 true
     */
    bool start_locked();

    /**
     * @brief 打开 SDL 音频设备并预创建 32 条音频流（由 start_locked 调用）
     * @return 初始化成功返回 true；失败时已完整复位部分创建的对象
     */
    bool initialize_audio();

    /**
     * @brief 查询当前线程是否为【命令线程】
     * @return 是命令线程返回 true（命令线程未启动时恒为 false）
     */
    bool IsCommandThread() const;

    /**
     * @brief 销毁已创建的 32 条流并关闭设备，复位设备格式快照
     * @note 调用前不得存在绑定关系；空指针幂等
     */
    void release_audio_objects();

    /**
     * @brief 重置全部运行期播放状态（停播、清缓存、清音效与 postmix）
     * @note 【命令线程】执行；设备与线程保留，通道音效经操作环异步移除
     */
    void reset_runtime_state();

    /**
     * @brief 拆除运行期资源：通道、流、设备、缓存、音效、队列与计数
     * @param join_thread 是否先停止并 join 命令线程（调用方禁止在命令线程内传 true）
     * @note 保留 data_manager_ 注入；结束后引擎处于完全停止状态
     */
    void teardown_runtime(bool join_thread);

    /**
     * @brief 丢弃队列中全部待执行命令，未完成的完成通知统一置失败并唤醒
     */
    void abort_pending_commands();

    /**
     * @brief 丢弃单条命令并通知等待方（调用方持 command_mutex_）
     * @param cmd 待丢弃命令
     */
    static void abandon_command_locked(Command& cmd);


    /**
     * @brief 更新音频流与设备的绑定状态
     */
    void update_stream_bindings();

    /**
     * @brief 设备状态唯一决策点（仅转发到 refresh_device_state()）
     * 有活跃通道时保证设备运行
     */
    void ensure_audio_device_running();

    /**
     * @brief 设备状态唯一决策点（仅转发到 refresh_device_state()）
     * 无活跃通道时暂停设备节省资源
     */
    void stop_audio_device_if_idle();

    /**
     * @brief 设备状态唯一决策点
     *
     * 每次在 device_mutex_ 内从原子量现算：
     *   should_run = !挂起 && 任一通道 Playing
     * 与 audio_device_playing_ 对齐——本函数是 audio_device_playing_ 的
     * 唯一写点，也是全引擎唯一允许调用 SDL_Resume/PauseAudioDevice 的
     * 位置（initialize_audio/Free 的设备开关节点除外）。
     * 音频回调线程禁止调用本函数（device_mutex_ 构成优先级反转入口，
     * 且 SDL 设备函数内部取设备锁）。
     */
    void refresh_device_state();

    /**
     * @brief 查询是否存在处于播放状态的通道
     */
    bool any_channel_playing() const;

    /**
     * @brief 周期检查 seek 超时挂起（由命令线程轮询调用）：
     *        扫描 pending_seek_gen_ != 0 的通道——已落地则恢复 Playing，
     *        超过最终时限则转 Error。
     */
    void poll_pending_seek();


    /**
     * @brief SDL 单流数据回调（静态兼容SDL接口）
     * 负责单通道音频数据读取与预处理
     * @param userdata 自定义用户数据(通道指针)
     * @param stream SDL 音频流对象
     * @param additional_amount 本次需要填充的数据量
     * @param total_amount 流内总待处理数据量
     */
    static void SDLCALL stream_callback(void* userdata, SDL_AudioStream* stream,
        int additional_amount, int total_amount);

    /**
     * @brief 单通道音频数据内部处理逻辑
     * @param channel 所属播放通道
     * @param stream SDL 音频流对象
     * @param additional_amount 本次需要填充的数据字节数
     */
    void handle_stream_data(AudioChannel* channel, SDL_AudioStream* stream,
        int additional_amount);

    /**
     * @brief SDL 全局混音后回调包装（静态兼容SDL接口）
     * @param userdata 自定义用户数据
     * @param spec 音频设备格式规格
     * @param buffer 混音后音频缓冲区
     * @param buflen 缓冲区字节长度
     */
    static void SDLCALL postmix_callback_wrapper(void* userdata,
        const SDL_AudioSpec* spec,
        float* buffer,
        int buflen);


    /**
     * @brief 检查并触发通道内定时同步回调
     * @param channel_id 通道编号
     * @param current_time_ms 当前系统时间(毫秒)
     */
    void check_sync_callbacks(int channel_id, uint64_t current_time_ms);

    /**
     * @brief 执行通道内所有待触发延迟回调
     * @param channel_id 通道编号
     */
    void execute_pending_callbacks(int channel_id);


    /**
     * @brief 根据资源标识获取音频数据对象（两段式查缓存）
     *        锁序规则：① 锁内查缓存 → ② 放锁调 mgr 懒加载 → ③ 锁内写缓存。
     *        永不在持 cache_mutex_ 时调用 mgr（全库锁层级 map→cache→setup）
     * @param key 音频资源唯一标识
     * @return 音频数据的共享所有权引用，未找到返回空引用
     */
    std::shared_ptr<AudioBase> get_audio_data(AudioKey key);

    /**
     * @brief 清理引擎缓存中不在使用的条目（每 CLEANUP_INTERVAL 个 PLAY 命令触发，
     *        命令线程执行）；erase 条目的析构在锁外发生
     */
    void cleanup_audio_cache();

    /**
     * @brief 查找当前空闲的播放通道
     * @return 空闲通道编号，无空闲通道返回 -1
     */
    int find_free_channel();

    /**
     * @brief 根据资源标识查找对应通道编号
     * @param key 音频资源唯一标识
     * @return 对应通道编号，未找到返回 -1
     */
    int find_channel_by_key(AudioKey key);

    /**
     * @brief 扩容临时缓冲区，保证容纳指定大小数据
     * @param size 所需最小字节数
     */
    void ensure_temp_buffer_size(uint64_t size);


    static constexpr int MAX_CHANNELS = MoeAudioCfg::MAX_CHANNELS;    // 最大并发播放通道数（值见 audio_config.h）
    static constexpr size_t MAX_COMMAND_QUEUE_SIZE = MoeAudioCfg::MAX_COMMAND_QUEUE_SIZE;   // 命令队列最大容纳数量
    static constexpr int CLEANUP_INTERVAL = MoeAudioCfg::CLEANUP_INTERVAL;   // 缓存清理时间间隔(帧)


    // 生命周期/设备控制锁：串行 Start/Free/Restart/Reset 提交/Suspend/Resume。
    // 锁序在全体锁的最外层；【命令线程】与【音频线程】禁止获取
    std::mutex control_mutex_;

    std::array<AudioChannel, MAX_CHANNELS> channels_;          // 32路播放通道数组

    SDL_AudioDeviceID audio_device_ = 0;                       // SDL 音频设备 ID
    SDL_AudioSpec device_spec_{};                              // 音频设备格式（初始化/建流/设备回调使用）
    std::atomic<int> device_freq_{ 0 };                        // 设备采样率快照（供跨线程只读查询）
    std::array<SDL_AudioStream*, MAX_CHANNELS> streams_;       // 预创建的 32 路 SDL 音频流
    std::vector<SDL_AudioStream*> active_streams_;             // 当前处于活跃状态的音频流列表
    std::mutex binding_mutex_;                                 // 流绑定操作互斥锁
    std::atomic<bool> audio_device_playing_{ false };          // 音频设备运行标记（唯一写点: refresh_device_state）

    std::atomic<bool> device_suspended_{ false };              // 系统级挂起标志（Suspend/Resume）
    std::atomic<SDL_ThreadID> audio_thread_id_{ 0 };           // 【音频线程】的线程 ID（用于线程检查）
    std::atomic<SDL_ThreadID> command_thread_id_{ 0 };         // 【命令线程】的线程 ID（用于线程自检）
    std::mutex device_mutex_;                                  // 设备状态转换互斥锁（音频线程禁止获取）

    std::vector<uint8_t> temp_buffer_;                         // 音频格式转换临时缓冲区

    AudioDataManager* data_manager_ = nullptr;                 // 关联音频资源管理器

    std::unordered_map<AudioKey, std::shared_ptr<AudioBase>> audio_cache_;   // 音频数据本地缓存（协同所有权）
    std::mutex cache_mutex_;                                   // 缓存访问互斥锁
    std::atomic<uint64_t> cache_generation_{ 0 };              // 缓存代际：清缓存时自增，阻止旧对象回填
    std::atomic<int> operations_count_{ 0 };                   // 操作计数，用于缓存清理判断

    std::queue<Command> command_queue_;                         // 异步命令队列
    std::mutex command_mutex_;                                 // 命令队列互斥锁
    std::condition_variable command_cv_;                       // 命令队列条件变量(唤醒线程)
    std::thread command_thread_;                                // 命令处理子线程
    std::atomic<bool> is_running_{ false };                    // 引擎运行状态标记
    std::atomic<int> reload_depth_{ 0 };                       // 资源重载窗口计数（ScopedReload 维护）

    EffectChain global_effects_;                               // 全局混音后音效链
    PostMixCallback postmix_callback_;                         // 全局混音后回调函数
    std::mutex postmix_mutex_;                                 // 混音回调访问互斥锁

    std::atomic<double> time_per_frame_ms_{ 0.0 };             // 单帧音频时长(毫秒)，跨线程只读
};
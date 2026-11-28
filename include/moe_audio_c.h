/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once

#include <stdint.h>   // int32_t / int64_t / uint64_t
#include <stdbool.h>  // bool
#include <stddef.h>   // size_t

/**
 * @file moe_audio_c.h
 * @brief MoeAudio 引擎的纯 C 接口（跨语言绑定入口）。
 *
 * 本头文件必须保持纯 C 可编译（不出现任何 C++ 类型），供 JNI、C#、Rust
 * 或任何具备 C FFI 能力的宿主语言使用。实现见 moe_audio_c.cpp，全部函数
 * 转发到 C++ 引擎，无独立逻辑。
 *
 * ======== 线程与异步约定 ========
 * 1. 异步命令组（play / stop / pause / resume / set_volume / set_loop）：
 *    提交到引擎内部命令队列，由命令线程在约 10ms 内执行。返回 MOE_AUDIO_OK
 *    仅表示“已接受”，不表示“已开始播放”；立即查询状态可能仍是旧值。
 * 2. 幂等语义：pause/resume（key 与 channel）设定目标状态而非翻转，
 *    重复提交同一目标不会产生状态反转；suspend/resume 同样幂等。
 *    连续两次 pause 不会像 toggle 那样“暂停又恢复”。
 * 3. 同步执行组：通道播放控制（play_on_channel/stop_channel/等）、音效、
 *    回调注册、postmix、全部查询——在调用者线程立即生效。
 * 4. 查询（is_playing/get_state/get_time_ms/get_position_ms 等）同步返回
 *    引擎原子快照。key 维度的 get_position_ms 需先查通道，seek 期间可能
 *    短暂等待；UI 高频查询请使用通道维度。
 * 5. moe_audio_update：仅允许固定单线程周期调用（驱动资源淘汰计时器）。
 *    生命周期操作（init/free/suspend/resume/热更新）进行中时跳过本次调用并返回 OK；
 *    计时器到期后由库内部命令线程执行淘汰（延迟不超过 10ms）。
 * 6. 同步回调（add_sync_callback 注册的 fn）在【音频线程】触发：
 *    回调内禁止阻塞、加锁、磁盘或网络 I/O，以及一切设备级/生命周期函数
 *    （后者会返回 MOE_AUDIO_ERR_WRONG_THREAD）。耗时操作必须转交宿主线程。
 *    违反这些约束会导致优先级反转、回调超时、输出欠载爆音，最终丢失音频设备。
 * 7. suspend/resume：任意线程可调用（【音频线程】除外，返回 WRONG_THREAD），
 *    供操作系统生命周期使用（Android onPause、音频焦点丢失）。
 *
 * ======== 其他约定 ========
 * - 键为 UTF-8、以 NUL 结尾的字符串；NULL 与空串被拒绝（INVALID_ARGUMENT）。
 * - 键在清单中写数字等价于其十进制字符串（"key": 2 等价 "key": "2"）。
 * - moe_audio_free 之后仅允许 init / free / suspend / resume /
 *   get_last_error / get_version / is_suspended；其余调用返回
 *   MOE_AUDIO_ERR_NOT_INITIALIZED。
 * - 热更新接口要求引擎已初始化；执行期间其他调用返回
 *   MOE_AUDIO_ERR_NOT_INITIALIZED，moe_audio_update 返回 OK 跳过本拍。
 *   硬更新失败后模块按未初始化处理，需用 moe_audio_init 恢复并重新传入解包口令。
 * - 失败细节通过 moe_audio_get_last_error() 获取（线程局部）。
 */
// ======== 导出宏 ========
// MOE_AUDIO_STATIC：使用静态库时定义，无修饰。
// MOE_AUDIO_EXPORTS：仅构建库时定义（由 CMake 以 PRIVATE 注入），表示导出。
// 其余情况（Windows 下的使用方）：自动使用 dllimport。
#if defined(MOE_AUDIO_STATIC)
#  define MOE_AUDIO_API
#elif defined(MOE_AUDIO_EXPORTS)
#  if defined(_WIN32) || defined(__CYGWIN__)
#    define MOE_AUDIO_API __declspec(dllexport)
#  else
#    define MOE_AUDIO_API __attribute__((visibility("default")))
#  endif
#elif defined(_WIN32)
#  define MOE_AUDIO_API __declspec(dllimport)
#else
#  define MOE_AUDIO_API
#endif
// ======== 版本 ========
#define MOE_AUDIO_VERSION_MAJOR 1
#define MOE_AUDIO_VERSION_MINOR 0
#define MOE_AUDIO_VERSION_PATCH 0
#define MOE_AUDIO_VERSION_STRING "1.0.0"
#ifdef __cplusplus
extern "C" {
#endif
    // ======== 基础枚举（显式值，构成 ABI 约定） ========
    /**
     * @brief 接口操作返回结果码
     * 失败详情可通过 moe_audio_get_last_error() 获取；异步接口返回 OK 仅代表命令入队成功。
     */
    typedef enum MOE_AUDIO_RESULT {
        MOE_AUDIO_OK = 0,                 ///< 成功（异步组：命令已接受）
        MOE_AUDIO_ERR_NOT_INITIALIZED,    ///< 引擎未初始化或已经释放
        MOE_AUDIO_ERR_INVALID_ARGUMENT,   ///< 参数非法（空指针、空键、通道越界等）
        MOE_AUDIO_ERR_KEY_NOT_FOUND,      ///< 指定的资源键未在清单中注册
        MOE_AUDIO_ERR_NOT_PLAYING,        ///< 目标键不在任何通道播放，无法附加音效
        MOE_AUDIO_ERR_WRONG_THREAD,       ///< 在【音频线程】调用了受限接口
        MOE_AUDIO_ERR_FX_QUEUE_FULL,      ///< 音效提交队列已满
        MOE_AUDIO_ERR_FAILED              ///< 通用未知失败
    } moe_audio_result;

    /**
     * @brief 音频资源播放状态枚举，与底层C++引擎状态一一映射
     */
    typedef enum MOE_AUDIO_STATE {
        MOE_AUDIO_STATE_NOT_LOADED = 0,   ///< 资源未加载或未注册
        MOE_AUDIO_STATE_PLAYING,          ///< 正在播放
        MOE_AUDIO_STATE_PAUSED,           ///< 已暂停，播放进度保留
        MOE_AUDIO_STATE_STOPED,           ///< 已停止，播放进度复位归零
        MOE_AUDIO_STATE_COMPLETED,        ///< 播放正常结束
        MOE_AUDIO_STATE_ERROR             ///< 播放异常
    } MOE_AUDIO_STATE;

    /**
     * @brief 通用同步回调函数类型
     * 回调运行于【音频线程】，禁止阻塞、加锁、I/O 及生命周期接口；耗时操作转交宿主线程。
     * @param user_data 用户自定义上下文指针
     */
    typedef void (*moe_audio_callback)(void* user_data);

    /**
     * @brief 混音后DSP全局后处理回调类型，硬件输出前原地修改音频缓冲
     * 回调运行于【音频线程】，必须遵守音频线程约束，不可执行阻塞操作。
     * @param buffer F32交织格式音频缓冲
     * @param frames 当前帧数量
     * @param channels 声道数
     * @param sample_rate 采样率
     * @param user_data 用户自定义上下文指针
     */
    typedef void (*moe_audio_postmix_fn)(float* buffer, int frames,
        int channels, int sample_rate,
        void* user_data);

    // ======== 生命周期 ========
    /**
     * @brief 初始化音频引擎并加载资源清单
     * 执行流程：解析资源清单 → 初始化音频后端 → 构造命令队列与通道管理器。
     * @param manifest_path 资源清单文件路径（相对路径相对于进程工作目录）
     * @param unpack_key 封包解密口令，无加密封包传入NULL；解密语义由清单pack字段决定
     * @return 操作结果码，重复调用会返回失败，释放后方可再次初始化
     */
    MOE_AUDIO_API moe_audio_result moe_audio_init(const char* manifest_path,
        const char* unpack_key);

    /**
     * @brief 销毁引擎、释放全部音频资源
     * 幂等接口，多次调用安全；调用后仅生命周期、版本、错误查询接口可用。
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_free(void);

    /**
     * @brief 驱动引擎定时任务，主要用于资源淘汰、超时回收
     * 需要外部固定单线程周期性调用；生命周期操作期间会跳过本次调用并返回 OK，不阻塞。
     * @param delta_ms 距离上一次update的时间间隔，单位毫秒
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_update(int64_t delta_ms);

    /**
     * @brief 全局引擎挂起接口（系统级暂停）
     * 暂停音频设备输出，所有通道状态冻结、时间停止；区别于单资源pause，不修改资源播放标记。
     * 幂等，适合 Android onPause 或音频焦点丢失场景；禁止在【音频线程】调用。
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_suspend_all(void);

    /**
     * @brief 全局引擎恢复接口，唤醒音频设备输出
     * 幂等；仅存在活跃播放通道时才会打开音频设备，减少资源占用。
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_resume_all(void);

    /**
     * @brief 查询引擎当前是否处于全局挂起状态
     * @return true 已全局挂起，false 正常运行
     */
    MOE_AUDIO_API bool moe_audio_is_suspended(void);

    /**
     * @brief 软热更新资源注册表：保留音频设备与命令线程
     * 同步阻塞。先解析校验清单；成功后停止全部播放、清空通道/缓存/音效/postmix，
     * 整体替换注册表并自动重载常驻资源。解析失败时现有资源与播放状态不变。
     * 执行期间其他线程调用返回 MOE_AUDIO_ERR_NOT_INITIALIZED，update 返回 OK 跳过。
     * @param manifest_path 资源清单路径；NULL 或空串表示复用上次成功加载的路径
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_reload_registry(const char* manifest_path);

    /**
     * @brief 硬更新：拆除并重建音频设备与命令线程，然后重载资源注册表
     * 同步阻塞。封包格式 provider 保留、解包口令沿用；成功后全部运行期状态重置。
     * 清单先解析校验：解析失败时设备与现有资源不变。执行阶段（设备重建/注册表应用）
     * 失败时模块处于未初始化状态，需重新调用 moe_audio_init 恢复（口令需重新传入）。
     * @param manifest_path 资源清单路径；NULL 或空串表示复用上次成功加载的路径
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_restart_and_reload(const char* manifest_path);

    // ======== 播放控制（key 维度；play/stop/pause/resume 为异步命令） ========
    /**
     * @brief 通过资源key播放音频，引擎自动分配空闲通道
     * 异步入队，返回OK仅表示命令接收；-1代表无限循环，正数为循环播放次数。
     * @param key 资源唯一标识UTF-8字符串
     * @param loop_count 循环次数，-1无限循环
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_play(const char* key, int32_t loop_count);

    /**
     * @brief 停止该键当前匹配到的第一个播放通道，播放进度复位
     * 异步命令。同一键可能同时存在于多个通道，本接口只停止最先找到的一个；
     * 需要停止全部通道时请按通道号逐个调用 moe_audio_stop_channel。
     * @param key 资源唯一标识UTF-8字符串
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_stop(const char* key);

    /**
     * @brief key维度暂停播放（幂等）
     * 设置目标状态为暂停，重复调用不会切换恢复；异步入队。
     * @param key 资源唯一标识UTF-8字符串
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_pause(const char* key);

    /**
     * @brief key维度恢复播放（幂等）
     * 设置目标状态为播放，重复调用无翻转效果；异步入队。
     * @param key 资源唯一标识UTF-8字符串
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_resume(const char* key);

    /**
     * @brief key维度淡出停止，音量平滑降到静音后自动stop
     * 提交音效队列，在下一个音频缓冲边界生效；队列满返回FX_QUEUE_FULL。
     * @param key 资源唯一标识UTF-8字符串
     * @param duration_ms 淡出时长，单位毫秒
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fade_out(const char* key,
        int64_t duration_ms);

    /**
     * @brief key维度跳转播放位置，异步seek命令
     * 仅Playing/Paused状态生效；越界时间会被钳位到合法区间；seek会清除淡入淡出、定时回调。
     * @param key 资源唯一标识UTF-8字符串
     * @param ms 目标播放时间，单位毫秒
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_seek(const char* key, int64_t ms);

    // ======== 播放控制（通道维度；在调用者线程同步执行） ========
    /**
     * @brief 在指定通道播放资源，同步执行
     * 通道范围 0~31；通道已有内容时会被本资源覆盖（同一通道只保留一个播放源）。
     * @param key 资源唯一标识UTF-8字符串
     * @param channel 目标通道编号 0~31
     * @param loop_count 循环次数，-1无限循环
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_play_on_channel(const char* key,
        int32_t channel,
        int32_t loop_count);
    /**
     * @brief 停止指定通道播放，进度复位，同步执行
     * @param channel 目标通道编号
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_stop_channel(int32_t channel);

    /**
     * @brief 通道维度暂停（幂等），同步执行
     * @param channel 目标通道编号
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_pause_channel(int32_t channel);

    /**
     * @brief 通道维度恢复播放（幂等），同步执行
     * @param channel 目标通道编号
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_resume_channel(int32_t channel);

    /**
     * @brief 清空通道全部状态、音效、回调绑定，重置通道为初始状态
     * @param channel 目标通道编号
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_clear_channel(int32_t channel);

    /**
     * @brief 通道维度淡出停止，音量平滑降到静音后停止通道
     * @param channel 目标通道编号
     * @param duration_ms 淡出时长，单位毫秒
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fade_out_channel(int32_t channel,
        int64_t duration_ms);

    /**
     * @brief 通道维度seek跳转，语义同key版本seek
     * 异步生效；通道未处于播放/暂停状态返回NOT_PLAYING。
     * @param channel 目标通道编号
     * @param ms 目标播放时间，单位毫秒
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_seek_channel(int32_t channel, int64_t ms);

    // ======== 参数与查询（key 维度；查询同步） ========
    /**
     * @brief 设置key对应通道音量，范围0.0~1.0，异步命令
     * 音量属于通道持久属性，stop不重置，仅clear_channel或者引擎释放时恢复默认0.7。
     * @param key 资源唯一标识UTF-8字符串
     * @param volume 目标音量 [0.0,1.0]
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_set_volume(const char* key, float volume);

    /**
     * @brief 读取key当前绑定通道的音量值，同步查询
     * @param key 资源唯一标识UTF-8字符串
     * @param out 输出音量浮点指针
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_volume(const char* key, float* out);

    /**
     * @brief 设置key循环次数，异步命令
     * @param key 资源唯一标识UTF-8字符串
     * @param loop_count 循环次数，-1无限循环
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_set_loop(const char* key, int32_t loop_count);

    /**
     * @brief 获取key当前循环次数配置，同步查询
     * @param key 资源唯一标识UTF-8字符串
     * @param out 输出循环次数指针
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_loop(const char* key, int32_t* out);

    /**
     * @brief 查询key对应的播放状态，同步快照读取
     * @param key 资源唯一标识UTF-8字符串
     * @return MOE_AUDIO_STATE 状态枚举
     */
    MOE_AUDIO_API MOE_AUDIO_STATE moe_audio_get_state(const char* key);

    /**
     * @brief 判断key是否正在播放，同步查询
     * @param key 资源唯一标识UTF-8字符串
     * @return true 播放中，false 非播放状态
     */
    MOE_AUDIO_API bool moe_audio_is_playing(const char* key);

    /**
     * @brief 获取key从play开始累计总播放时长（毫秒），seek不会清零，循环持续累加
     * @param key 资源唯一标识UTF-8字符串
     * @param out_ms 输出累计时长指针
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_time_ms(const char* key, int64_t* out_ms);

    /**
     * @brief 获取音频资源原始总时长（毫秒），同步查询
     * @param key 资源唯一标识UTF-8字符串
     * @param out_ms 输出总时长指针
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_duration_ms(const char* key, int64_t* out_ms);

    /**
     * @brief 获取当前播放帧序号（采样帧，非毫秒）
     * @param key 资源唯一标识UTF-8字符串
     * @param out_frames 输出帧号指针
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_position(const char* key, uint64_t* out_frames);

    /**
     * @brief 获取当前循环轮次内播放位置毫秒数，循环播放会回绕；区别于累计get_time_ms
     * @param key 资源唯一标识UTF-8字符串
     * @param out_ms 输出当前轮次内的位置指针
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_position_ms(const char* key, int64_t* out_ms);

    // ======== 参数与查询（通道维度） ========
    /**
     * @brief 设置指定通道音量 [0.0,1.0]
     * @param channel 目标通道编号
     * @param volume 目标音量
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_set_channel_volume(int32_t channel, float volume);

    /**
     * @brief 获取通道当前音量
     * @param channel 目标通道编号
     * @param out 音量输出指针
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_channel_volume(int32_t channel, float* out);

    /**
     * @brief 获取通道循环次数配置
     * @param channel 目标通道编号
     * @param out 循环次数输出指针
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_channel_loop(int32_t channel, int32_t* out);

    /**
     * @brief 查询通道播放状态
     * @param channel 目标通道编号
     * @return MOE_AUDIO_STATE 状态枚举
     */
    MOE_AUDIO_API MOE_AUDIO_STATE moe_audio_get_channel_state(int32_t channel);

    /**
     * @brief 判断通道是否正在播放
     * @param channel 目标通道编号
     * @return true 播放中
     */
    MOE_AUDIO_API bool moe_audio_is_channel_playing(int32_t channel);

    /**
     * @brief 获取通道当前播放帧序号
     * @param channel 目标通道编号
     * @param out_frames 帧号输出指针
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_channel_position(int32_t channel, uint64_t* out_frames);

    /**
     * @brief 通道维度当前轮次播放位置（毫秒），原子读无锁，适合UI高频轮询
     * @param channel 目标通道编号
     * @param out_ms 当前轮次位置输出指针
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_channel_position_ms(int32_t channel, int64_t* out_ms);

    /**
     * @brief 通道维度累计播放时长（毫秒），自play开始持续累加
     * @param channel 目标通道编号
     * @param out_ms 累计时长输出指针
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_channel_time_ms(int32_t channel, int64_t* out_ms);

    /**
     * @brief 获取通道绑定资源的总时长（毫秒）
     * @param channel 目标通道编号
     * @param out_ms 总时长输出指针
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_channel_duration_ms(int32_t channel, int64_t* out_ms);

    // ======== 设备信息 ========
    /**
     * @brief 获取音频设备实际采样率，引擎初始化后固定不变
     * 所有资源加载后都会重采样到此采样率；未初始化返回0。
     * @param out_hz 采样率输出指针，单位Hz
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_sample_rate(int32_t* out_hz);

    // ======== 键与通道映射 ========
    /**
     * @brief 查询key当前绑定的通道编号，不在播放则输出-1
     * @param key 资源唯一标识UTF-8字符串
     * @param out_channel 通道编号输出指针，无绑定写入-1
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_channel_of(const char* key,
        int32_t* out_channel);

    /**
     * @brief 查询通道绑定的资源key，写入调用方提供缓冲区
     * 缓冲区不足自动截断；空闲通道写入空字符串，输出UTF-8带结束符。
     * @param channel 目标通道编号
     * @param buf 接收key字符串缓冲区
     * @param buf_size 缓冲区总字节大小
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_get_key_of_channel(int32_t channel,
        char* buf, size_t buf_size);

    // ======== 音效（key 维度；要求该键正在播放，否则 NOT_PLAYING） ========
    // 生效时机：立即返回，变更最迟在下一个音频缓冲边界生效（10~50ms）。
    // 所有变更按提交顺序应用，不会交错丢失（clear 后紧跟的 add 不会误清）。
    // 队列满：非音频线程短暂重试后返回 FX_QUEUE_FULL；音频线程内为尽力而为
    // （丢弃并记录日志）。链上同时存活的音效上限为 128 个，超出后丢弃。
     /**
      * @brief 为key添加回声音效
      * @param key 资源唯一标识UTF-8字符串
      * @param delay_ms 回声延迟时间（ms）
      * @param decay 衰减系数 0~1
      * @return 操作结果码
      */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_add_echo(const char* key,
        float delay_ms, float decay);

    /**
     * @brief 为key添加混响音效
     * @param key 资源唯一标识UTF-8字符串
     * @param room_size 房间大小系数
     * @param damping 高频阻尼系数
     * @param wet 湿信号比例
     * @param dry 干信号比例
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_add_reverb(const char* key,
        float room_size, float damping,
        float wet, float dry);

    /**
     * @brief 为key添加低通滤波器
     * @param key 资源唯一标识UTF-8字符串
     * @param cutoff_hz 截止频率 Hz
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_add_lowpass(const char* key, float cutoff_hz);

    /**
     * @brief 为key添加高通滤波器
     * @param key 资源唯一标识UTF-8字符串
     * @param cutoff_hz 截止频率 Hz
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_add_highpass(const char* key, float cutoff_hz);

    /**
     * @brief 为key添加淡入效果
     * @param key 资源唯一标识UTF-8字符串
     * @param duration_ms 淡入持续时长 ms
     * @param start_vol 起始音量
     * @param target_vol 目标音量
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_add_fade_in(const char* key,
        int64_t duration_ms,
        float start_vol, float target_vol);

    /**
     * @brief 清空key所在通道上挂载的全部音效链
     * @param key 资源唯一标识UTF-8字符串
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_clear(const char* key);

    // ======== 音效（全局混音后；作用于所有通道） ========
    // 生效时机同上。注意：全局链只在音频设备运行时应用操作；挂起或无活跃通道
    // 期间提交的操作会留在操作环中等待，恢复后按顺序生效。
     /**
      * @brief 添加全局回声，作用于全部通道混音结果
      * @param delay_ms 回声延迟时间（ms）
      * @param decay 衰减系数
      * @return 操作结果码
      */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_global_add_echo(float delay_ms, float decay);

    /**
     * @brief 添加全局混响，作用于全部通道混音结果
     * @param room_size 房间大小系数
     * @param damping 高频阻尼系数
     * @param wet 湿信号比例
     * @param dry 干信号比例
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_global_add_reverb(float room_size, float damping,
        float wet, float dry);

    /**
     * @brief 添加全局低通滤波
     * @param cutoff_hz 截止频率 Hz
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_global_add_lowpass(float cutoff_hz);

    /**
     * @brief 添加全局高通滤波
     * @param cutoff_hz 截止频率 Hz
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_global_add_highpass(float cutoff_hz);

    /**
     * @brief 添加全局淡入曲线，作用于主混音总线
     * @param duration_ms 淡入时长 ms
     * @param start_vol 起始音量
     * @param target_vol 目标音量
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_global_add_fade_in(int64_t duration_ms,
        float start_vol, float target_vol);

    /**
     * @brief 清空全局总线全部音效
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_global_clear(void);

    // ======== 音效（通道维度；通道未播放时音效保留，下次播放生效） ========
    /**
     * @brief 向指定通道添加回声音效
     * @param channel 目标通道编号
     * @param delay_ms 回声延迟时间 ms
     * @param decay 衰减系数
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_add_echo_to_channel(int32_t channel,
        float delay_ms, float decay);

    /**
     * @brief 向指定通道添加混响音效
     * @param channel 目标通道编号
     * @param room_size 房间大小系数
     * @param damping 高频阻尼系数
     * @param wet 湿信号比例
     * @param dry 干信号比例
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_add_reverb_to_channel(int32_t channel,
        float room_size, float damping,
        float wet, float dry);

    /**
     * @brief 向指定通道添加低通滤波器
     * @param channel 目标通道编号
     * @param cutoff_hz 截止频率 Hz
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_add_lowpass_to_channel(int32_t channel,
        float cutoff_hz);

    /**
     * @brief 向指定通道添加高通滤波器
     * @param channel 目标通道编号
     * @param cutoff_hz 截止频率 Hz
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_add_highpass_to_channel(int32_t channel,
        float cutoff_hz);

    /**
     * @brief 向指定通道添加淡入效果
     * @param channel 目标通道编号
     * @param duration_ms 淡入时长 ms
     * @param start_vol 起始音量
     * @param target_vol 目标音量
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_add_fade_in_to_channel(int32_t channel,
        int64_t duration_ms,
        float start_vol, float target_vol);

    /**
     * @brief 清空指定通道挂载的全部音效
     * @param channel 目标通道编号
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_fx_clear_channel(int32_t channel);

    // ======== 自定义 DSP（混音后、输出硬件前） ========
    /**
     * @brief 设置全局postmix后处理回调，NULL则清除原有回调
     * 回调运行于音频线程；回调内部允许提交fx音效接口，零锁提交。
     * @param fn 后处理回调函数指针
     * @param user_data 用户自定义上下文
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_set_postmix_handler(moe_audio_postmix_fn fn,
        void* user_data);

    /**
     * @brief 清除全局postmix回调
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_clear_postmix_handler(void);

    // ======== 同步回调 ========
    /**
     * @brief 为key注册时间点同步回调
     * ms>=0：播放到达该毫秒位置触发；ms<0：播放停止/播放结束触发。
     * 回调运行在【音频线程】，必须遵守线程约束；回调内调用 fx 接口是允许的。
     * @param key 资源唯一标识UTF-8字符串
     * @param ms 触发时间点（ms），负数代表结束回调
     * @param fn 回调函数指针
     * @param user_data 用户上下文
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_add_sync_callback(const char* key, int64_t ms,
        moe_audio_callback fn,
        void* user_data);

    /**
     * @brief 移除该key上所有未触发的同步定时回调
     * @param key 资源唯一标识UTF-8字符串
     * @return 操作结果码
     */
    MOE_AUDIO_API moe_audio_result moe_audio_clear_sync_callbacks(const char* key);

    // ======== 错误与版本 ========
    /**
     * @brief 获取当前线程上一次失败的错误描述字符串
     * 线程局部存储；成功调用不会覆盖旧错误；返回指针永久非NULL。
     * @return UTF-8错误字符串
     */
    MOE_AUDIO_API const char* moe_audio_get_last_error(void);

    /**
     * @brief 获取打包版本整数：(major << 16) | (minor << 8) | patch
     * @return 版本编码整数
     */
    MOE_AUDIO_API int moe_audio_get_version(void);
#ifdef __cplusplus
}
#endif

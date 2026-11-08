/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

/*
 * moe_audio_c.h — MoeAudio 引擎纯 C 门面（跨语言绑定入口）
 *
 * 本头文件必须保持纯 C 可编译（不出现任何 C++ 类型），供 JNI / C# /
 * Rust / 任何具备 C FFI 能力的宿主语言消费。实现见 moe_audio_c.cpp，
 * 全部函数为对 C++ 引擎的薄转发，无独立逻辑。
 *
 * ── 线程与异步契约 ──────────────────────────────────────────────
 * 1. 异步命令组（play / stop / pause / resume / set_volume / set_loop）：
 *    提交进引擎内部命令队列，由命令线程在 ~10ms 内执行。返回 MOE_AUDIO_OK
 *    仅表示"已接受"，不表示"已开播"——立即查询状态可能仍为旧值。
 * 2. 幂等语义：pause/resume（key 与 channel）为设定目标状态而非翻转，
 *    重复提交同一目标不会产生状态反转；suspend/resume 同样幂等。
 *    连续两次 pause 不会像 toggle 那样"暂停又恢复"。
 * 3. 同步执行组：通道走带（play_on_channel/stop_channel/...）、音效、
 *    回调注册、postmix、全部查询——在调用者线程立即生效。
 * 4. 查询（is_playing/get_state/get_time_ms/get_position_ms 等）同步返回
 *    引擎原子快照。get_position_ms 的 key 维度需先查通道，seek 期间可能
 *    短暂等待；UI 高频查询请用通道维度。
 * 5. moe_audio_update：仅允许固定单线程周期调用（驱动资源淘汰计时器）。
 *    生命周期操作（init/free/suspend/resume）进行中时跳拍返回 OK；
 *    计时器到期后由库内部命令线程执行淘汰（延迟 ≤10ms）。
 * 6. 同步回调（add_sync_callback 注册的 fn）在 SDL 音频回调线程触发：
 *    实现内禁止阻塞、加锁、磁盘/网络 IO 与一切设备级/生命周期函数
 *    （后者会返回 MOE_AUDIO_ERR_WRONG_THREAD）。重活必须转交宿主线程。
 *    违约后果：优先级反转 → 回调超时 → 输出欠载爆音 → 音频设备丢失。
 * 7. suspend/resume：任意线程可调（音频线程除外，返回 WRONG_THREAD），
 *    供操作系统生命周期使用（Android onPause / 音频焦点丢失）。
 *
 * ── 其他约定 ───────────────────────────────────────────────────
 * - 键为 UTF-8、NUL 结尾字符串；NULL 与空串被拒绝（INVALID_ARGUMENT）。
 * - 键在清单中写数字等价于其十进制字符串（"key": 2 等价 "key": "2"）。
 * - moe_audio_free 之后仅允许 init / free / suspend / resume /
 *   get_last_error / get_version / is_suspended；其余调用返回
 *   MOE_AUDIO_ERR_NOT_INITIALIZED。
 * - 失败细节通过 moe_audio_get_last_error() 获取（线程局部）。
 */

#pragma once
#include <stdint.h>   /* int32_t / int64_t / uint64_t */
#include <stdbool.h>  /* bool */
#include <stddef.h>   /* size_t */

/* 导出宏：
 *   MOE_AUDIO_STATIC  —— 静态库消费：无修饰
 *   MOE_AUDIO_EXPORTS —— 仅构建库时定义（由 CMake PRIVATE 注入）：导出
 *   其余（Windows）    —— dllimport
 */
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

/* 版本 */
#define MOE_AUDIO_VERSION_MAJOR 1
#define MOE_AUDIO_VERSION_MINOR 0
#define MOE_AUDIO_VERSION_PATCH 0
#define MOE_AUDIO_VERSION_STRING "1.0.0"

#ifdef __cplusplus
extern "C" {
#endif

/* ── 基础枚举（显式值，构成 ABI 契约）────────────────────────── */

/** 操作结果。失败细节见 moe_audio_get_last_error()。 */
typedef enum MOE_AUDIO_RESULT {
    MOE_AUDIO_OK = 0,                 /**< 成功（异步组：命令已接受） */
    MOE_AUDIO_ERR_NOT_INITIALIZED,    /**< 引擎未初始化或已释放 */
    MOE_AUDIO_ERR_INVALID_ARGUMENT,   /**< 参数无效（NULL/空键/越界通道等） */
    MOE_AUDIO_ERR_KEY_NOT_FOUND,      /**< 键未在资源清单中注册 */
    MOE_AUDIO_ERR_NOT_PLAYING,        /**< 键不在任何通道上播放（音效无处附着） */
    MOE_AUDIO_ERR_WRONG_THREAD,       /**< 音频回调线程内禁止的调用 */
    MOE_AUDIO_ERR_FX_QUEUE_FULL,      /**< 音效操作队列满（非音频线程背压超时） */
    MOE_AUDIO_ERR_FAILED              /**< 一般性失败 */
} moe_audio_result;

/** 播放状态（与引擎 MOE_AudioState 一一对应） */
typedef enum MOE_AUDIO_STATE {
    MOE_AUDIO_STATE_NOT_LOADED = 0,   /**< 资源未加载/未注册 */
    MOE_AUDIO_STATE_PLAYING,          /**< 播放中 */
    MOE_AUDIO_STATE_PAUSED,           /**< 已暂停（进度保留） */
    MOE_AUDIO_STATE_STOPED,           /**< 已停止（进度复位） */
    MOE_AUDIO_STATE_COMPLETED,        /**< 播放完成 */
    MOE_AUDIO_STATE_ERROR             /**< 异常 */
} MOE_AUDIO_STATE;

/** 通用回调：fn(user_data)。
 *  在 SDL 音频线程触发，禁止阻塞/加锁/IO/设备与生命周期函数（见头注释 6）。 */
typedef void (*moe_audio_callback)(void* user_data);

/** 混音后 DSP 回调：对最终 F32 交织缓冲原地处理，输出到硬件前调用。
 *  在音频设备线程触发，线程约束同上。 */
typedef void (*moe_audio_postmix_fn)(float* buffer, int frames,
                                     int channels, int sample_rate,
                                     void* user_data);

/* ── 生命周期 ─────────────────────────────────────────────────── */

/** 初始化引擎并加载音频资源清单。
 *  manifest_path 必须是真实文件系统的绝对路径；unpack_key 为封包口令，
 *  语义由清单 pack 字段指定的封包格式定义，无封包资源可传 NULL。
 *  重复初始化返回 FAILED（先 moe_audio_free）。 */
MOE_AUDIO_API moe_audio_result moe_audio_init(const char* manifest_path,
                                               const char* unpack_key);

/** 释放引擎全部资源。幂等。此后仅生命周期/错误/版本函数可用。 */
MOE_AUDIO_API moe_audio_result moe_audio_free(void);

/** 驱动资源淘汰计时器。必须由固定单线程周期调用（如每秒 1000），
 *  无资源淘汰需求可不调。跳拍语义：生命周期操作进行中时本拍被跳过并
 *  返回 OK（不阻塞调用线程）；计时器到期后由库内部命令线程执行淘汰。 */
MOE_AUDIO_API moe_audio_result moe_audio_update(int64_t delta_ms);

/** 系统级挂起：暂停音频设备，全部通道状态原样保留、时间冻结；
 *  恢复后从冻结点无缝继续。挂起期间新播放命令照常执行（静默）。
 *  幂等。用于 Android onPause / 音频焦点丢失。禁止在同步回调内调用
 *  （返回 WRONG_THREAD）。与按键的 pause/resume 是不同层面：
 *  本组作用于整个引擎的输出，不改变任何键的播放状态。 */
MOE_AUDIO_API moe_audio_result moe_audio_suspend_all(void);

/** 系统级恢复（幂等）：有通道在播才唤醒设备。 */
MOE_AUDIO_API moe_audio_result moe_audio_resume_all(void);

/** 查询系统级挂起状态。 */
MOE_AUDIO_API bool moe_audio_is_suspended(void);

/* ── 走带控制（key 维度；play/stop/pause/resume 异步命令）───────── */

/** 自动分配通道播放。loop_count: -1 无限循环，N 播放 N 遍。 */
MOE_AUDIO_API moe_audio_result moe_audio_play(const char* key, int32_t loop_count);

/** 停止该键所在全部通道（进度复位）。 */
MOE_AUDIO_API moe_audio_result moe_audio_stop(const char* key);

/** 幂等暂停：目标状态=已暂停。重复提交不会翻转。 */
MOE_AUDIO_API moe_audio_result moe_audio_pause(const char* key);

/** 幂等恢复：目标状态=播放中。重复提交不会翻转。 */
MOE_AUDIO_API moe_audio_result moe_audio_resume(const char* key);

/** 渐弱至静音后自动停止该键所在通道。
 * 淡出音效经操作队列提交，最迟下一音频缓冲边界生效；队列满时
 * 非音频线程返回 FX_QUEUE_FULL。 */
MOE_AUDIO_API moe_audio_result moe_audio_fade_out(const char* key,
                                                  int64_t duration_ms);

/** 跳转播放位置（key 维度，异步命令）。仅 Playing/Paused 生效，Stoped/Completed
 *  为 no-op；副作用：取消一次性效果（淡入/淡出）、清定时同步回调、保留结束回调；
 *  目标 ms 越界 clamp 到 [0, 总时长]。返回 OK 仅表示已入队，~10ms 内生效，
 *  立即查询 get_position 可能仍为旧值。 */
MOE_AUDIO_API moe_audio_result moe_audio_seek(const char* key, int64_t ms);

/* ── 走带控制（通道维度；同步执行于调用者线程，混音主接口）────── */

/** 在指定通道播放（占用中通道按引擎抢占语义处理）。通道范围 0..31。 */
MOE_AUDIO_API moe_audio_result moe_audio_play_on_channel(const char* key,
                                                          int32_t channel,
                                                          int32_t loop_count);

MOE_AUDIO_API moe_audio_result moe_audio_stop_channel(int32_t channel);
MOE_AUDIO_API moe_audio_result moe_audio_pause_channel(int32_t channel);   /* 幂等 */
MOE_AUDIO_API moe_audio_result moe_audio_resume_channel(int32_t channel);  /* 幂等 */

/** 清空通道全部状态、资源与回调。 */
MOE_AUDIO_API moe_audio_result moe_audio_clear_channel(int32_t channel);

MOE_AUDIO_API moe_audio_result moe_audio_fade_out_channel(int32_t channel,
                                                           int64_t duration_ms);

/** 跳转播放位置（通道维度，异步命令）。语义同 moe_audio_seek；
 *  通道越界或非 Playing/Paused 返回 NOT_PLAYING。 */
MOE_AUDIO_API moe_audio_result moe_audio_seek_channel(int32_t channel, int64_t ms);

/* ── 参数与查询（key 维度；查询同步）──────────────────────────── */

/** 轨道音量（0.0~1.0）：通道属性，默认 0.7，跨播放/停止保留（Play 不重置），
 *  仅 clear_channel 与模块释放时复位为默认。异步命令。 */
MOE_AUDIO_API moe_audio_result moe_audio_set_volume(const char* key, float volume);

/** 读取轨道音量；未注册键返回 KEY_NOT_FOUND，未在播键读得 0。 */
MOE_AUDIO_API moe_audio_result moe_audio_get_volume(const char* key, float* out);

MOE_AUDIO_API moe_audio_result moe_audio_set_loop(const char* key, int32_t loop_count);
MOE_AUDIO_API moe_audio_result moe_audio_get_loop(const char* key, int32_t* out);

/** 播放状态；未注册键返回 MOE_AUDIO_STATE_NOT_LOADED。 */
MOE_AUDIO_API MOE_AUDIO_STATE moe_audio_get_state(const char* key);

MOE_AUDIO_API bool moe_audio_is_playing(const char* key);

/** 已播放时长（毫秒）：自 Play 起累计，seek 不重置、loop 持续累加；
 *  当前播放位置请用 moe_audio_get_position_ms。 */
MOE_AUDIO_API moe_audio_result moe_audio_get_time_ms(const char* key, int64_t* out_ms);

/** 总时长（毫秒）。 */
MOE_AUDIO_API moe_audio_result moe_audio_get_duration_ms(const char* key, int64_t* out_ms);

/** 当前播放帧位置（设备采样率下的帧；需要毫秒请用
 *  moe_audio_get_position_ms）。 */
MOE_AUDIO_API moe_audio_result moe_audio_get_position(const char* key, uint64_t* out_frames);

/** 当前轮内播放位置（毫秒）。seek 后跳到目标、循环时回绕；
 *  与 get_time_ms（自 Play 起的累计时长）不同。异步 seek 生效前
 *  查询可能仍为旧值；key 维度 seek 期间可能短暂等待。 */
MOE_AUDIO_API moe_audio_result moe_audio_get_position_ms(const char* key, int64_t* out_ms);

/* ── 参数与查询（通道维度）────────────────────────────────────── */

MOE_AUDIO_API moe_audio_result moe_audio_set_channel_volume(int32_t channel, float volume);
MOE_AUDIO_API moe_audio_result moe_audio_get_channel_volume(int32_t channel, float* out);
MOE_AUDIO_API moe_audio_result moe_audio_get_channel_loop(int32_t channel, int32_t* out);

MOE_AUDIO_API MOE_AUDIO_STATE moe_audio_get_channel_state(int32_t channel);
MOE_AUDIO_API bool moe_audio_is_channel_playing(int32_t channel);

MOE_AUDIO_API moe_audio_result moe_audio_get_channel_position(int32_t channel, uint64_t* out_frames);

/** 通道维度当前轮内播放位置（毫秒）；纯原子读，无锁。语义同
 *  moe_audio_get_position_ms。 */
MOE_AUDIO_API moe_audio_result moe_audio_get_channel_position_ms(int32_t channel, int64_t* out_ms);

/** 通道维度已播放时长（毫秒），语义同 moe_audio_get_time_ms。 */
MOE_AUDIO_API moe_audio_result moe_audio_get_channel_time_ms(int32_t channel, int64_t* out_ms);
MOE_AUDIO_API moe_audio_result moe_audio_get_channel_duration_ms(int32_t channel, int64_t* out_ms);

/* ── 设备信息 ─────────────────────────────────────────────────── */

/** 设备实际播放采样率(Hz)。init 成功后有效；设备未就绪返回 0。
 *  资源在加载/打开时已重采样到该率，因此它也是所有通道的播放采样率。
 *  该值在引擎构造期确定，之后只读。 */
MOE_AUDIO_API moe_audio_result moe_audio_get_sample_rate(int32_t* out_hz);

/* ── 键↔通道映射 ──────────────────────────────────────────────── */

/** 查询键当前所在通道；不在任何通道时 *out_channel = -1。 */
MOE_AUDIO_API moe_audio_result moe_audio_get_channel_of(const char* key,
                                                         int32_t* out_channel);

/** 查询通道绑定的键，写入调用方缓冲区（UTF-8，含 NUL）。
 *  缓冲区不足时截断；空通道写入空串。 */
MOE_AUDIO_API moe_audio_result moe_audio_get_key_of_channel(int32_t channel,
                                                            char* buf, size_t buf_size);

/* ── 音效（key 维度；要求该键正在播放，否则 NOT_PLAYING）─────────
 * 生效时机：立即返回，变更最迟在下一个音频缓冲边界生效（10~50ms），
 * 所有变更按提交总序应用，无交错丢失（clear 后紧跟的 add 不会误清）。
 * 队列满：非音频线程经短背压后返回 FX_QUEUE_FULL；音频线程内为尽力而为
 * （丢弃并记日志）。链上同时存活上限 128 个音效，超出丢弃。 */

MOE_AUDIO_API moe_audio_result moe_audio_fx_add_echo(const char* key,
                                                      float delay_ms, float decay);
MOE_AUDIO_API moe_audio_result moe_audio_fx_add_reverb(const char* key,
                                                       float room_size, float damping,
                                                       float wet, float dry);
MOE_AUDIO_API moe_audio_result moe_audio_fx_add_lowpass(const char* key, float cutoff_hz);
MOE_AUDIO_API moe_audio_result moe_audio_fx_add_highpass(const char* key, float cutoff_hz);
MOE_AUDIO_API moe_audio_result moe_audio_fx_add_fade_in(const char* key,
                                                        int64_t duration_ms,
                                                        float start_vol, float target_vol);

/** 清空该键所在通道的全部音效。 */
MOE_AUDIO_API moe_audio_result moe_audio_fx_clear(const char* key);

/* ── 音效（全局混音后；作用于所有通道）───────────────────────────
 * 时序同上；另注：全局链仅在音频设备运行时排空应用——挂起/无活跃通道
 * 期间提交的全局音效操作停环等待，恢复后按序生效。 */

MOE_AUDIO_API moe_audio_result moe_audio_fx_global_add_echo(float delay_ms, float decay);
MOE_AUDIO_API moe_audio_result moe_audio_fx_global_add_reverb(float room_size, float damping,
                                                              float wet, float dry);
MOE_AUDIO_API moe_audio_result moe_audio_fx_global_add_lowpass(float cutoff_hz);
MOE_AUDIO_API moe_audio_result moe_audio_fx_global_add_highpass(float cutoff_hz);
MOE_AUDIO_API moe_audio_result moe_audio_fx_global_add_fade_in(int64_t duration_ms,
                                                               float start_vol, float target_vol);
MOE_AUDIO_API moe_audio_result moe_audio_fx_global_clear(void);

/* ── 音效（通道维度；通道未在播时音效保留，下次播放生效）───────── */

MOE_AUDIO_API moe_audio_result moe_audio_fx_add_echo_to_channel(int32_t channel,
                                                                 float delay_ms, float decay);
MOE_AUDIO_API moe_audio_result moe_audio_fx_add_reverb_to_channel(int32_t channel,
                                                                  float room_size, float damping,
                                                                  float wet, float dry);
MOE_AUDIO_API moe_audio_result moe_audio_fx_add_lowpass_to_channel(int32_t channel,
                                                                    float cutoff_hz);
MOE_AUDIO_API moe_audio_result moe_audio_fx_add_highpass_to_channel(int32_t channel,
                                                                     float cutoff_hz);
MOE_AUDIO_API moe_audio_result moe_audio_fx_add_fade_in_to_channel(int32_t channel,
                                                                    int64_t duration_ms,
                                                                    float start_vol, float target_vol);
MOE_AUDIO_API moe_audio_result moe_audio_fx_clear_channel(int32_t channel);

/* ── 自定义 DSP（混音后、输出硬件前）───────────────────────────── */

/** 设置全局混音后处理回调；fn 为 NULL 时等价于清空。
 *  回调在音频设备线程触发，线程约束见头注释 6。
 *  回调内调用音效接口（fx_*，含全局组）合法：与同步回调同走零锁提交路径。
 *  全局音效变更仅在设备运行时排空生效（挂起期间停环等待）。 */
MOE_AUDIO_API moe_audio_result moe_audio_set_postmix_handler(moe_audio_postmix_fn fn,
                                                             void* user_data);
MOE_AUDIO_API moe_audio_result moe_audio_clear_postmix_handler(void);

/* ── 同步回调 ─────────────────────────────────────────────────── */

/** 注册同步回调。ms >= 0：播放到该毫秒时触发；ms < 0：播放结束/停止时触发。
 *  回调在 SDL 音频线程执行，约束见头注释 6。
 *  回调内调用音效接口（fx_*）合法：经线程私有暂存提交，零锁零分配。 */
MOE_AUDIO_API moe_audio_result moe_audio_add_sync_callback(const char* key, int64_t ms,
                                                           moe_audio_callback fn,
                                                           void* user_data);

/** 清空该键全部未触发的同步回调。 */
MOE_AUDIO_API moe_audio_result moe_audio_clear_sync_callbacks(const char* key);

/* ── 错误与版本 ───────────────────────────────────────────────── */

/** 最近一次失败的描述（线程局部）。成功调用不覆盖。永不返回 NULL。 */
MOE_AUDIO_API const char* moe_audio_get_last_error(void);

/** 打包版本号：(major<<16) | (minor<<8) | patch */
MOE_AUDIO_API int moe_audio_get_version(void);

#ifdef __cplusplus
}
#endif

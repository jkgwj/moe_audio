/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include <SDL3/SDL_audio.h>   // DEFAULT_FORMAT 需要 SDL_AudioFormat 类型

// ========================================================================
// audio_config.h —— 统一编译期配置入口
//
// 全库可配置项的唯一来源（值只写在这里，改配置只动这一个文件）：
//   数值/容量类 → 下方 MoeAudioCfg 命名空间的 inline constexpr；
//   条件编译开关 → 顶部宏区（#if/#ifdef 无法用 constexpr 表达）。
// 运行期可变配置（MoeAudioConfig 结构体）留待以后单独引入，且只放
// 只读/热更友好项（需单独评估线程安全）。
// ========================================================================

// ═══ 编译期开关（宏：用于 #if/#ifdef，无法 constexpr 化）══════════════════

// 启用字符串命令系统（#ifdef 条件编译，注释此行以禁用，零编译开销）
#define AUDIO_ENABLE_COMMAND

// USE_STRING_AUDIO_KEY 见 core/audio_types.h（切换 AudioKey 类型，宏驱动 #if）

// ═══ 数值 / 容量配置（inline constexpr，编译期常量）═══════════════════════

namespace MoeAudioCfg {

// ── 音频设备 ──
inline constexpr int DEFAULT_FREQUENCY = 44100;                    // 采样率(Hz)
inline constexpr int DEFAULT_CHANNELS  = 2;                        // 声道数
inline constexpr SDL_AudioFormat DEFAULT_FORMAT = SDL_AUDIO_F32;   // 内部混音格式【勿改：全引擎假设 F32】

// ── 走带与命令 ──
inline constexpr int   MAX_CHANNELS           = 32;   // 最大并发播放通道数（channels_ 数组大小）
inline constexpr int   MAX_COMMAND_QUEUE_SIZE = 100;  // 命令队列最大容纳数量
inline constexpr int   CLEANUP_INTERVAL       = 100;  // 引擎缓存清理间隔（每 N 个 PLAY 命令）
inline constexpr int   COMMAND_TICK_MS        = 10;   // 命令线程轮询/自愈周期

// ── 音量 ──
inline constexpr float DEFAULT_VOLUME = 0.7f;   // 轨道默认音量（跨播放/停止保留，Play 不重置）

// ── 音效链容量（非必要勿改：改变内存占用与并发上限，语义经多轮审查定死）──
inline constexpr size_t FX_MAX_LIVE             = 128;  // 链上同时存活上限
inline constexpr size_t FX_OP_RING              = 64;   // 操作环容量（单缓冲周期内的变更请求上限）
inline constexpr size_t FX_RETIRE_CAP           = 128;  // 处置环容量 = FX_MAX_LIVE（整链 CLEAR 的结构上限）
inline constexpr size_t FX_STASH_CAP            = 8;    // 音频线程满环暂存容量
inline constexpr int    FX_BACKPRESSURE_RETRIES = 50;   // 非音频线程满环重试次数
inline constexpr int    FX_BACKPRESSURE_MS      = 1;    // 单次重试间隔(ms)

// ── 资源淘汰 ──
inline constexpr int EVICTION_INTERVAL_MS = 60000;  // 淘汰检查间隔（每 N ms 清一次当下非活跃）
inline constexpr int MAX_ACTIVE_RESOURCES = 13;     // 活跃资源上限（超限即时清理旁路）

// ── 诊断 ──
inline constexpr int READ_WATCHDOG_MS = 1;   // 音频线程 read 超时告警阈值(ms)

// ── 预缓冲（prefetch）──
inline constexpr int PREFETCH_RING_MS        = 50;    // 环形缓冲深度(ms)，构造转帧 = ms*设备率/1000
inline constexpr int PREFETCH_CHUNK_MS       = 20;    // 填充线程单次 read_next 上限(ms)
inline constexpr int PREFETCH_POLL_MS        = 2;     // 填充线程背压/信号轮询间隔(ms)
inline constexpr int PREFETCH_SEEK_WARN_MS    = 50;   // seek 慢告警阈值(ms)
inline constexpr int PREFETCH_SEEK_TIMEOUT_MS = 500;  // seek 防御性超时(ms)，超时后不回滚
inline constexpr int PREFETCH_SEEK_STUCK_MS   = 2000; // seek 落地兜底超时(ms)：挂起超此即转 Error

// ── 默认值 ──
inline constexpr int DEFAULT_FADE_MS = 500;  // fade_out 默认淡出时长(ms)

} // namespace MoeAudioCfg

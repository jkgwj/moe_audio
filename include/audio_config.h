#pragma once

// 编译时配置宏

// 启用字符串命令系统 (注释此行以禁用，零编译开销)
#define AUDIO_ENABLE_COMMAND

// 最大音频通道数
#define AUDIO_MAX_CHANNELS 32

// 命令队列最大长度
#define AUDIO_MAX_COMMAND_QUEUE_SIZE 100

// 缓存清理间隔 (每 N 次操作触发一次清理)
#define AUDIO_CLEANUP_INTERVAL 100

// 默认采样率
#define AUDIO_DEFAULT_FREQUENCY 44100

// 默认通道音量（轨道音量：跨播放/停止保留，Play 不重置）
#define AUDIO_DEFAULT_VOLUME 0.7f

// 默认声道数
#define AUDIO_DEFAULT_CHANNELS 2

// 默认音频格式 (SDL 内部混音使用 F32)
#define AUDIO_DEFAULT_FORMAT SDL_AUDIO_F32

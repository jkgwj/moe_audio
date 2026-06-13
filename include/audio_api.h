#pragma once

// audio_api.h — 音频模块唯一公开入口
// 上层代码只需 #include "audio_api.h" 即可使用全部音频功能

// 基础类型
#include "audio_types.h"
#include "audio_config.h"

// 音频数据
#include "audio_base.h"
#include "audio_data/pcm_audio_data.h"
#include "audio_data/stream_audio_data.h"
#include "audio_data/file_stream_audio.h"
#include "audio_data/network_stream_audio.h"
#include "audio_data/generated_audio.h"

// 音频效果
#include "audio_effect.h"
#include "effect_chain.h"
#include "effects/echo_effect.h"
#include "effects/reverb_effect.h"
#include "effects/lowpass_effect.h"
#include "effects/highpass_effect.h"
#include "effects/pitch_effect.h"
#include "effects/fade_in_effect.h"
#include "effects/fade_out_effect.h"

// 引擎
#include "audio_engine.h"
//资源管理器
#include "audio_data_manager.h"

// 字符串命令 (受 AUDIO_ENABLE_COMMAND 控制)
#ifdef AUDIO_ENABLE_COMMAND
#include "audio_command.h"
#endif


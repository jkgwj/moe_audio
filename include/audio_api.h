/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once

/**
 * @file audio_api.h
 * @brief 音频模块的 C++ 聚合头：引入常用类型、数据源、音效、引擎与资源管理器。
 * @note 模块入口类见 moe_audio.h；纯 C 接口见 moe_audio_c.h；
 *       封包格式接口见 pack/pack_provider.h。
 */

// 基础类型
#include "core/audio_types.h"
#include "core/audio_config.h"

// 音频数据
#include "data/audio_base.h"
#include "data/sources/pcm_audio_data.h"
#include "data/stream_audio_data.h"
#include "data/sources/file_stream_audio.h"
#include "data/sources/network_stream_audio.h"
#include "data/sources/generated_audio.h"

// 音频效果
#include "engine/audio_effect.h"
#include "engine/effect_chain.h"
#include "engine/effects/echo_effect.h"
#include "engine/effects/reverb_effect.h"
#include "engine/effects/lowpass_effect.h"
#include "engine/effects/highpass_effect.h"
#include "engine/effects/pitch_effect.h"
#include "engine/effects/fade_in_effect.h"
#include "engine/effects/fade_out_effect.h"

// 引擎
#include "engine/audio_engine.h"
//资源管理器
#include "resource/audio_data_manager.h"

// 字符串命令 (受 AUDIO_ENABLE_COMMAND 控制)
#ifdef AUDIO_ENABLE_COMMAND
#include "engine/audio_command.h"
#endif


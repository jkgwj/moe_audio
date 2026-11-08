/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

// MA_NO_DEVICE_IO: miniaudio 在本库中仅作解码器使用（设备播放走 SDL3
// 音频流），裁掉其自带的所有设备播放后端（WASAPI/ALSA/AAudio/OpenSL 等），
// 减小编译体积与产物体积；解码器（wav/flac/mp3 + stb_vorbis）完整保留。
#define MA_NO_DEVICE_IO
#define STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c"
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

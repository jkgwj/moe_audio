/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "resource/moe_audio_resource.h"
#include <optional>

// 从 JSON 清单解析音频资源
std::optional<AudioResourceOut> parse_audio_manifest(const std::string& json_path);

// 将音频资源清单导出为 JSON
bool write_audio_manifest(const std::string& json_path, const AudioResourceOut& manifest);

/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "resource/moe_audio_resource.h"
#include <optional>

// ========================================================================
// 音频资源清单的 JSON 解析与导出
// ========================================================================

/**
 * @brief 从 JSON 清单解析音频资源
 * @param json_path 清单文件路径
 * @return 解析成功返回清单对象；文件无法打开或内容无效时返回空
 */
std::optional<AudioResourceOut> parse_audio_manifest(const std::string& json_path);

/**
 * @brief 将音频资源清单导出为 JSON
 * @param json_path 输出文件路径
 * @param manifest 待导出的清单
 * @return 写入成功返回 true
 */
bool write_audio_manifest(const std::string& json_path, const AudioResourceOut& manifest);

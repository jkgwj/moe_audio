// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "resource/detail/audio_resource_manifest.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include "LL_MOE_LOG.h"

using json = nlohmann::json;

// 清单 type 字段解析。旧版字符串（MoeAudioStream / MoeAudioStreamShare）
// 是 "PackagedStream + pack:"moe"" 的兼容别名，仅在此处存在。
static MOE_AudioType parse_audio_type(const std::string& type_str) {
    if (type_str == "PCM")             return MOE_AudioType::PCM;
    if (type_str == "Generated")       return MOE_AudioType::Generated;
    if (type_str == "FileStream")      return MOE_AudioType::FileStream;
    if (type_str == "PackagedStream")  return MOE_AudioType::PackagedStream;
    if (type_str == "MoeAudioStream")       return MOE_AudioType::PackagedStream; // 兼容旧写法
    if (type_str == "MoeAudioStreamShare")   return MOE_AudioType::PackagedStream; // 兼容旧写法
    if (type_str == "NetworkStream")        return MOE_AudioType::NetworkStream;
    return MOE_AudioType::PCM;
}

static std::string audio_type_to_string(MOE_AudioType type) {
    switch (type) {
    case MOE_AudioType::PCM:            return "PCM";
    case MOE_AudioType::Generated:      return "Generated";
    case MOE_AudioType::FileStream:     return "FileStream";
    case MOE_AudioType::PackagedStream: return "PackagedStream";
    case MOE_AudioType::NetworkStream: return "NetworkStream";
    }
    return "PCM";
}

static const char* mgr_mod_to_key(_AudioMgrMod mod) {
    switch (mod) {
    case _AudioMgrMod::Pinned: return "pinned";
    case _AudioMgrMod::Lazy:   return "lazy";
    case _AudioMgrMod::Manual: return "manual";
    }
    return "lazy";
}

static _AudioMgrMod key_to_mgr_mod(const std::string& key) {
    if (key == "pinned") return _AudioMgrMod::Pinned;
    if (key == "manual") return _AudioMgrMod::Manual;
    return _AudioMgrMod::Lazy;
}

// 解析条目的封包格式标识。
// 新清单写 "pack" 字段；旧清单无该字段时按旧语义映射：
//   - 旧类型字符串 MoeAudioStream / MoeAudioStreamShare → 格式本身就是 moe
//   - 其余类型：no_pack=true → 原始文件（空格式）；no_pack=false/缺省 → moe 封包
//     （旧行为：带口令的 PCM 资源走 moe 全量解包）
static std::string parse_pack_format(const json& entry_json,
                                     const std::string& type_str) {
    if (entry_json.contains("pack") && entry_json["pack"].is_string()) {
        return entry_json["pack"].get<std::string>();
    }
    if (type_str == "MoeAudioStream" || type_str == "MoeAudioStreamShare") {
        return "moe";
    }
    if (type_str == "FileStream" || type_str == "NetworkStream") {
        return std::string();  // 旧路径这两个类型从不走封包解包
    }
    bool no_pack = entry_json.value("no_pack", false);
    return no_pack ? std::string() : std::string("moe");
}

std::optional<AudioResourceOut> parse_audio_manifest(const std::string& json_path) {
    std::ifstream file(json_path);
    if (!file.is_open()) {
        LL_MOE_ERROR("parse_audio_manifest: 无法打开文件 {}", json_path);
        return std::nullopt;
    }

    json j;
    try {
        file >> j;
    } catch (const std::exception& e) {
        LL_MOE_ERROR("parse_audio_manifest: JSON解析失败 {}", e.what());
        return std::nullopt;
    }

    AudioResourceOut manifest;
    manifest.BasePath = j.value("base_path", "");

    if (!j.contains("resources") || !j["resources"].is_object()) {
        LL_MOE_ERROR("parse_audio_manifest: 缺少 'resources' 字段");
        return std::nullopt;
    }

    const auto& res = j["resources"];
    for (const auto& [mod_key, entries_json] : res.items()) {
        _AudioMgrMod mod = key_to_mgr_mod(mod_key);
        _AudioResourceData res_data;
        res_data.mod = mod;

        for (const auto& entry_json : entries_json) {
            AudioResourceEntry entry;

            // 解析 key：字符串键模式下接受 JSON 字符串或数字（数字转为十进制字符串，
            // 与 AudioCommand 数字 token 的转换规则一致）
            if (!entry_json.contains("key")) {
                LL_MOE_ERROR("parse_audio_manifest: 条目缺少 'key' 字段，跳过");
                continue;
            }
#if USE_STRING_AUDIO_KEY
            if (entry_json["key"].is_number()) {
                entry.key = std::to_string(entry_json["key"].get<long long>());
            } else {
                entry.key = entry_json["key"].get<std::string>();
            }
#else
            entry.key = entry_json["key"].get<int>();
#endif
            entry.file_path = entry_json.value("file", "");
            std::string type_str = entry_json.value("type", "PCM");
            entry.type = parse_audio_type(type_str);
            entry.pack_format = parse_pack_format(entry_json, type_str);

            res_data.add(entry);
        }

        manifest.ResourceMap[mod] = std::move(res_data);
    }

    LL_MOE_INFO("parse_audio_manifest: 成功解析清单 '{}', base_path='{}'",
                json_path, manifest.BasePath);
    return manifest;
}

bool write_audio_manifest(const std::string& json_path, const AudioResourceOut& manifest) {
    json j;
    j["base_path"] = manifest.BasePath;
    json resources = json::object();

    for (const auto& [mod, res_data] : manifest.ResourceMap) {
        json entries = json::array();
        for (const auto& entry : res_data.data) {
            json e;
            e["key"] = entry.key;
            e["file"] = entry.file_path;
            e["type"] = audio_type_to_string(entry.type);
            e["pack"] = entry.pack_format;
            entries.push_back(std::move(e));
        }
        resources[mgr_mod_to_key(mod)] = std::move(entries);
    }

    j["resources"] = std::move(resources);

    std::ofstream file(json_path);
    if (!file.is_open()) {
        LL_MOE_ERROR("write_audio_manifest: 无法创建文件 {}", json_path);
        return false;
    }

    file << j.dump(2);
    LL_MOE_INFO("write_audio_manifest: 已导出清单到 '{}'", json_path);
    return true;
}

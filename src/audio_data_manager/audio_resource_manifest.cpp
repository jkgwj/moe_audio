#include "serialization/audio_resource_manifest.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include "LL_MOE_LOG.h"

using json = nlohmann::json;

static MOE_AudioType parse_audio_type(const std::string& type_str) {
    if (type_str == "PCM")             return MOE_AudioType::PCM;
    if (type_str == "Generated")       return MOE_AudioType::Generated;
    if (type_str == "FileStream")      return MOE_AudioType::FileStream;
    if (type_str == "MoeAudioStream")       return MOE_AudioType::MoeAudioStream;
    if (type_str == "MoeAudioStreamShare") return MOE_AudioType::MoeAudioStreamShare;
    if (type_str == "NetworkStream")        return MOE_AudioType::NetworkStream;
    return MOE_AudioType::PCM;
}

static std::string audio_type_to_string(MOE_AudioType type) {
    switch (type) {
    case MOE_AudioType::PCM:            return "PCM";
    case MOE_AudioType::Generated:      return "Generated";
    case MOE_AudioType::FileStream:     return "FileStream";
    case MOE_AudioType::MoeAudioStream:      return "MoeAudioStream";
    case MOE_AudioType::MoeAudioStreamShare: return "MoeAudioStreamShare";
    case MOE_AudioType::NetworkStream:       return "NetworkStream";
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

#if USE_STRING_AUDIO_KEY
            entry.key = entry_json.value("key", "");
#else
            entry.key = entry_json.value("key", 0);
#endif
            entry.file_path = entry_json.value("file", "");
            entry.type = parse_audio_type(entry_json.value("type", "PCM"));
            entry.no_pack = entry_json.value("no_pack", false);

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
            e["no_pack"] = entry.no_pack;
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

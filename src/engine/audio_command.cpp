// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "engine/audio_command.h"

#ifdef AUDIO_ENABLE_COMMAND

#include "engine/audio_engine.h"
#include <sstream>
#include <vector>
#include <cctype>

// 按空格分割字符串
static std::vector<std::string> split_args(const std::string& s) {
    std::vector<std::string> result;
    std::istringstream iss(s);
    std::string token;
    while (iss >> token) {
        result.push_back(token);
    }
    return result;
}

// 检查字符串是否为整数
static bool is_integer(const std::string& s, int& out) {
    try {
        size_t pos;
        out = std::stoi(s, &pos);
        return pos == s.size();
    } catch (...) {
        return false;
    }
}

// 检查字符串是否为浮点数
static bool is_float(const std::string& s, float& out) {
    try {
        size_t pos;
        out = std::stof(s, &pos);
        return pos == s.size();
    } catch (...) {
        return false;
    }
}

bool AudioCommand::parse_key(const std::string& token, AudioKey& key) {
    int int_val;
    if (is_integer(token, int_val)) {
#if USE_STRING_AUDIO_KEY
        // 数字 token 转字符串，与清单数字键的转换规则一致（"key": 2 → "2"）
        key = std::to_string(int_val);
#else
        key = int_val;
#endif
        return true;
    }
#if USE_STRING_AUDIO_KEY
    key = token;
    return true;
#else
    return false;
#endif
}

bool AudioCommand::parse_play(const std::string& args, AudioKey& key,
                               int& channel, int& loop, float& vol) {
    auto tokens = split_args(args);
    if (tokens.empty()) return false;

    // 第一个 token 是 key
    if (!parse_key(tokens[0], key)) return false;

    // 解析可选参数
    for (size_t i = 1; i < tokens.size(); ++i) {
        const std::string& t = tokens[i];

        if (t.rfind("channel=", 0) == 0) {
            int val;
            if (is_integer(t.substr(8), val)) channel = val;
        } else if (t.rfind("loop=", 0) == 0) {
            int val;
            if (is_integer(t.substr(5), val)) loop = val;
        } else if (t.rfind("vol=", 0) == 0) {
            float val;
            if (is_float(t.substr(4), val)) {
                vol = (val < 0.0f) ? 0.0f : ((val > 1.0f) ? 1.0f : val);
            }
        }
    }
    return true;
}

static const char* state_to_string(MOE_AudioState state) {
    switch (state) {
    case MOE_AudioState::NotLoaded: return "NotLoaded";
    case MOE_AudioState::Playing:   return "Playing";
    case MOE_AudioState::Paused:    return "Paused";
    case MOE_AudioState::Stoped:    return "Stoped";
    case MOE_AudioState::Completed: return "Completed";
    case MOE_AudioState::Error:     return "Error";
    default:                        return "Unknown";
    }
}

bool AudioCommand::execute(AudioEngine* engine, const std::string& cmd,
                           ResultCallback on_result) {
    if (!engine || cmd.empty()) {
        if (on_result) on_result(-1, "invalid engine or empty command");
        return false;
    }

    auto tokens = split_args(cmd);
    if (tokens.empty()) {
        if (on_result) on_result(-1, "empty command");
        return false;
    }

    const std::string& action = tokens[0];
    std::string args;
    if (tokens.size() > 1) {
        for (size_t i = 1; i < tokens.size(); ++i) {
            if (i > 1) args += " ";
            args += tokens[i];
        }
    }

    // play 命令
    if (action == "play") {
        AudioKey key;
        int channel = -1;
        int loop = 1;
        float vol = 1.0f;

        if (!parse_play(args, key, channel, loop, vol)) {
            if (on_result) on_result(-1, "failed to parse play command");
            return false;
        }

        if (channel >= 0) {
            engine->Play_ex(key, channel, loop);
        } else {
            engine->Play_ex(key, loop);
        }

        if (vol != 1.0f) {
            engine->set_volume(key, vol);
        }

        if (on_result) on_result(0, "play started");
        return true;
    }

    // stop 命令
    if (action == "stop") {
        AudioKey key;
        if (!parse_key(args, key)) {
            if (on_result) on_result(-1, "failed to parse stop command");
            return false;
        }
        engine->Stop(key);
        if (on_result) on_result(0, "stop executed");
        return true;
    }

    // pause 命令
    if (action == "pause") {
        AudioKey key;
        if (!parse_key(args, key)) {
            if (on_result) on_result(-1, "failed to parse pause command");
            return false;
        }
        engine->Paused(key);
        if (on_result) on_result(0, "pause executed");
        return true;
    }

    // volume 命令
    if (action == "volume") {
        auto vol_tokens = split_args(args);
        if (vol_tokens.size() < 2) {
            if (on_result) on_result(-1, "usage: volume <key> <0.0-1.0>");
            return false;
        }
        AudioKey key;
        if (!parse_key(vol_tokens[0], key)) {
            if (on_result) on_result(-1, "invalid key");
            return false;
        }
        float vol;
        if (!is_float(vol_tokens[1], vol)) {
            if (on_result) on_result(-1, "invalid volume value");
            return false;
        }
        engine->set_volume(key, vol);
        if (on_result) on_result(0, "volume set");
        return true;
    }

    // loop 命令
    if (action == "loop") {
        auto loop_tokens = split_args(args);
        if (loop_tokens.size() < 2) {
            if (on_result) on_result(-1, "usage: loop <key> <N>");
            return false;
        }
        AudioKey key;
        if (!parse_key(loop_tokens[0], key)) {
            if (on_result) on_result(-1, "invalid key");
            return false;
        }
        int loop_count;
        if (!is_integer(loop_tokens[1], loop_count)) {
            if (on_result) on_result(-1, "invalid loop count");
            return false;
        }
        engine->set_loop_count(key, loop_count);
        if (on_result) on_result(0, "loop count set");
        return true;
    }

    // state 命令
    if (action == "state") {
        AudioKey key;
        if (!parse_key(args, key)) {
            if (on_result) on_result(-1, "invalid key");
            return false;
        }
        MOE_AudioState state = engine->get_state(key);
        int ch = engine->get_channel(key);
        std::string result = "state=";
        result += state_to_string(state);
        if (ch >= 0) {
            result += " channel=" + std::to_string(ch);
            result += " time_ms=" + std::to_string(engine->get_channel_time_ms(ch));
            result += " duration_ms=" + std::to_string(engine->get_channel_duration_ms(ch));
        }
        if (on_result) on_result(0, result);
        return true;
    }

    // list_channels 命令
    if (action == "list_channels") {
        std::string result;
        for (int i = 0; i < 32; ++i) {
            MOE_AudioState st = engine->get_channel_state(i);
            if (st == MOE_AudioState::Stoped) continue;
            AudioKey key = engine->get_key(i);
            result += "ch" + std::to_string(i) + ": ";
            result += state_to_string(st);
            result += " time_ms=" + std::to_string(engine->get_channel_time_ms(i));
            result += " duration_ms=" + std::to_string(engine->get_channel_duration_ms(i));
            result += "\n";
        }
        if (result.empty()) result = "all channels idle";
        if (on_result) on_result(0, result);
        return true;
    }

    // 未知命令
    if (on_result) on_result(-1, "unknown command: " + action);
    return false;
}

#endif // AUDIO_ENABLE_COMMAND

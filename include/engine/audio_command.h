/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "core/audio_types.h"
#include "core/audio_config.h"
#include <functional>
#include <string>

#ifdef AUDIO_ENABLE_COMMAND

// ========================================================================
// AudioCommand — 音频字符串命令系统
//
// 提供基于字符串的异步音频指令解析与执行能力，执行结果通过回调函数返回。
// 支持播放、停止、暂停、调节音量/循环、查询状态、列出通道等指令，
// 统一约定命令格式，外部可通过文本指令操控音频引擎。
// 支持命令列表：
//   play <key> [channel=N] [loop=N] [vol=0.0-1.0]
//   stop <key>
//   pause <key>
//   volume <key> <0.0-1.0>
//   loop <key> <N>
//   state <key>
//   list_channels
// ========================================================================

class AudioEngine; // 前向声明，音频引擎主类

class AudioCommand {
public:
    /**
     * @brief 命令执行结果回调类型
     * @param error_code 错误码，0表示执行成功
     * @param result 命令执行返回的文本结果信息
     */
    using ResultCallback = std::function<void(int error_code, const std::string& result)>;

    /**
     * @brief 解析并执行音频命令字符串
     * @param engine 音频引擎实例指针
     * @param cmd 待执行的完整命令字符串
     * @param on_result 执行结果回调，可为空
     * @return 命令解析并提交成功返回 true，解析失败返回 false
     */
    static bool execute(AudioEngine* engine, const std::string& cmd,
        ResultCallback on_result = nullptr);

private:
    /**
     * @brief 解析 play 命令的参数
     * @param args play 命令后续参数字符串
     * @param key [out] 解析得到的音频资源标识
     * @param channel [out] 目标通道编号
     * @param loop [out] 循环次数
     * @param vol [out] 播放音量
     * @return 参数解析成功返回 true，解析失败返回 false
     */
    static bool parse_play(const std::string& args, AudioKey& key,
        int& channel, int& loop, float& vol);

    /**
     * @brief 从字符串令牌解析音频资源标识
     * @param token 单个字符串令牌
     * @param key [out] 解析得到的音频资源标识
     * @return 解析成功返回 true，解析失败返回 false
     */
    static bool parse_key(const std::string& token, AudioKey& key);
};

#endif // AUDIO_ENABLE_COMMAND
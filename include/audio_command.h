#pragma once
#include "audio_types.h"
#include "audio_config.h"
#include <functional>
#include <string>

#ifdef AUDIO_ENABLE_COMMAND

// 字符串命令系统
// 异步执行，结果通过回调返回
// 命令格式:
//   play <key> [channel=N] [loop=N] [vol=0.0-1.0]
//   stop <key>
//   pause <key>
//   volume <key> <0.0-1.0>
//   loop <key> <N>
//   state <key>
//   list_channels

class AudioEngine; // 前向声明

class AudioCommand {
public:
    using ResultCallback = std::function<void(int error_code, const std::string& result)>;

    // 解析并执行命令字符串
    // engine: AudioEngine 实例
    // cmd: 命令字符串
    // on_result: 结果回调 (可选，在命令执行完成后调用)
    // 返回 true 表示命令已提交，false 表示解析失败
    static bool execute(AudioEngine* engine, const std::string& cmd,
                        ResultCallback on_result = nullptr);

private:
    // 命令解析
    static bool parse_play(const std::string& args, AudioKey& key,
                           int& channel, int& loop, float& vol);
    static bool parse_key(const std::string& token, AudioKey& key);
};

#endif // AUDIO_ENABLE_COMMAND

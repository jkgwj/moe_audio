#pragma once
#include "audio_types.h"

// 音频数据抽象基类
// 所有音频数据源 (内存PCM、磁盘流、网络流、程序生成) 都继承此类
class AudioBase {
public:
    virtual ~AudioBase() = default;

    // 获取音频格式规格 (采样率、声道数、格式)
    virtual SDL_AudioSpec get_audio_spec() const = 0;

    // 获取音频总帧数
    // 流式数据源可能返回 0 或 UINT64_MAX 表示未知长度
    virtual uint64_t get_total_frames() const = 0;

    // 读取音频帧数据到缓冲区
    // buffer: 输出缓冲区 (调用者分配)
    // frame_count: 期望读取的帧数
    // start_frame: 起始帧偏移 (PCM共享读取时需要，流式数据忽略)
    // 返回实际读取的帧数
    virtual uint64_t read_frames(void* buffer, uint64_t frame_count,
                                  uint64_t start_frame = 0) = 0;

    // 检查音频数据是否有效
    virtual bool is_valid() const = 0;

    // 获取音频总时长 (毫秒)
    virtual int get_duration_ms() const = 0;

    // 重置到起始位置，loop 绕回时调用。流式数据需重写，PCM 无需操作
    virtual void restart() {}

    // 释放资源
    virtual void free() = 0;

    // 工具方法: 计算每帧字节数
    int get_bytes_per_frame() const {
        SDL_AudioSpec spec = get_audio_spec();
        return (SDL_AUDIO_BITSIZE(spec.format) / 8) * spec.channels;
    }

    // 工具方法: 毫秒转帧数
    uint64_t ms_to_frames(int time_ms) const {
        SDL_AudioSpec spec = get_audio_spec();
        if (spec.freq == 0) return 0;
        return static_cast<uint64_t>(static_cast<int64_t>(time_ms) * spec.freq / 1000);
    }

    // 工具方法: 帧数转毫秒
    int frames_to_ms(uint64_t frames) const {
        SDL_AudioSpec spec = get_audio_spec();
        if (spec.freq == 0) return 0;
        return static_cast<int>(frames * 1000 / spec.freq);
    }

    // 公开成员: 音频元信息 (同步回调等)
    MOE_AudioInfo info;
};

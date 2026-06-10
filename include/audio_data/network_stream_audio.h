#pragma once
#include "audio_data/stream_audio_data.h"
#include <vector>
#include <functional>
#include <mutex>

// 网络音频流
// 从网络 socket 接收音频数据，边收边播放
// 内部使用环形缓冲区解耦网络接收和音频播放
// 实际的网络传输由外部模块负责，通过 push_data() 喂入数据
class NetworkStreamAudio : public StreamAudioData {
public:
    NetworkStreamAudio();
    ~NetworkStreamAudio() override;

    // 初始化，设置音频格式
    // spec: 网络音频的原始格式
    // output_spec: 引擎期望的输出格式
    bool init(const SDL_AudioSpec& spec, const SDL_AudioSpec& output_spec);

    // 喂入网络接收到的音频数据 (可从任意线程调用)
    // 返回实际写入的字节数
    uint64_t push_data(const void* data, uint64_t size);

    // 标记网络流结束 (服务器关闭连接时调用)
    void mark_eof();

    // 设置缓冲区欠载回调 (缓冲区空了但还没 EOF 时触发)
    using UnderrunCallback = std::function<void()>;
    void set_underrun_callback(UnderrunCallback cb);

    // StreamAudioData 接口
    std::unique_ptr<StreamAudioData> clone() const override;
    bool open() override;
    void close() override;
    bool is_eof() const override;
    int64_t seek_frame(uint64_t frame) override;

    // AudioBase 接口
    SDL_AudioSpec get_audio_spec() const override;
    uint64_t get_total_frames() const override;
    uint64_t read_frames(void* buffer, uint64_t frame_count,
                         uint64_t start_frame = 0) override;
    bool is_valid() const override;
    int get_duration_ms() const override;
    void free() override;

private:
    SDL_AudioSpec audio_spec_{};
    SDL_AudioSpec output_spec_{};

    // 环形缓冲区
    std::vector<uint8_t> ring_buffer_;
    uint64_t ring_capacity_ = 0;
    uint64_t ring_write_pos_ = 0;    // 网络线程写入位置
    uint64_t ring_read_pos_ = 0;     // 音频线程读取位置
    std::mutex buffer_mutex_;

    bool eof_signaled_ = false;      // 外部已标记 EOF
    bool eof_consumed_ = false;      // 缓冲数据已全部读完
    bool is_valid_ = false;

    UnderrunCallback underrun_callback_;
};

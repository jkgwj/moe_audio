#pragma once
#include "audio_data/stream_audio_data.h"
#include <functional>

// 程序化生成音频
// 由回调函数实时生成音频数据 (合成器、噪声、测试音等)
class GeneratedAudio : public StreamAudioData {
public:
    // 生成器回调: (buffer, frames, channels, sample_rate) -> 填充 buffer
    // buffer 是 float* 交织格式，范围 [-1.0, 1.0]
    using GeneratorFunc = std::function<void(
        float* buffer, int frames, int channels, int sample_rate)>;

    GeneratedAudio();
    ~GeneratedAudio() override;

    // 设置生成参数
    // spec: 输出音频格式 (为 F32)
    // generator: 生成回调
    // total_frames: 总帧数 (0 表示无限)
    bool setup(const SDL_AudioSpec& spec, GeneratorFunc generator,
               uint64_t total_frames = 0);

    // 预设生成器: 正弦波
    static GeneratorFunc sine_wave(float frequency = 440.0f, float amplitude = 0.5f);

    // 预设生成器: 方波
    static GeneratorFunc square_wave(float frequency = 440.0f, float amplitude = 0.3f);

    // 预设生成器: 白噪声
    static GeneratorFunc white_noise(float amplitude = 0.3f);

    // 预设生成器: 扫频 (从 freq_start 到 freq_end，持续 sweep_duration_ms)
    static GeneratorFunc sweep(float freq_start, float freq_end,
                               int sweep_duration_ms, float amplitude = 0.5f);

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
    GeneratorFunc generator_;
    uint64_t total_frames_ = 0;
    bool is_valid_ = false;
    bool started_ = false;
};

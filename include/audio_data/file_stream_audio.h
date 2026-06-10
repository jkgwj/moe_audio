#pragma once
#include "audio_data/stream_audio_data.h"
#include "miniaudio.h"
#include <string>

// 磁盘文件流式音频，通过 miniaudio 直接流式解码播放
// 支持 WAV/FLAC/MP3/Vorbis 等 miniaudio 支持的格式
// 无加密层，不依赖 MoePack，每次 Play 通过 clone() 创建独立解码实例
class FileStreamAudio : public StreamAudioData {
public:
    explicit FileStreamAudio(const std::string& file_path);
    ~FileStreamAudio() override;

    // StreamAudioData 接口
    bool open() override;
    void close() override;
    bool is_eof() const override;
    int64_t seek_frame(uint64_t frame) override;
    std::unique_ptr<StreamAudioData> clone() const override;

    // AudioBase 接口
    SDL_AudioSpec get_audio_spec() const override;
    uint64_t get_total_frames() const override;
    uint64_t read_frames(void* buffer, uint64_t frame_count,
                         uint64_t start_frame = 0) override;
    bool is_valid() const override;
    int get_duration_ms() const override;
    void free() override;

private:
    std::string file_path_;
    ma_decoder decoder_{};
    bool decoder_initialized_ = false;
    bool eof_ = false;

    SDL_AudioSpec output_spec_{};
    uint64_t total_pcm_frames_ = 0;

    static SDL_AudioFormat _to_sdl_format(ma_format fmt);
};

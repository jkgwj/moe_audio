#pragma once
#include "audio_data/stream_audio_data.h"
#include "MoeStreamReader.h"
#include "miniaudio.h"
#include <string>

// 流式加密音频数据, 继承 StreamAudioData
// 桥接 MoeStreamReader (逐块解密) 和 ma_decoder (解码)
// 每次 Play 通过 clone() 创建独立实例, 各有独立的文件句柄和解密状态
class MoeStreamAudioData : public StreamAudioData {
public:
    MoeStreamAudioData(const std::string& file_path, const std::string& password);
    ~MoeStreamAudioData() override;

    // 预派生密钥材料，供 Manager 在创建原型后调用
    // 完成一次 Argon2id 密钥派生并缓存，后续 clone 的 open 直接复用
    bool prepare_key();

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
    MoeStreamReader reader_;
    ma_decoder decoder_{};
    bool decoder_initialized_ = false;
    bool eof_ = false;

    SDL_AudioSpec output_spec_{};
    uint64_t total_pcm_frames_ = 0;

    std::string file_path_;
    std::string password_;

    // 缓存的预派生密钥材料 (由 prepare_key() 填充，clone 时拷贝)
    MoeKeyMaterial key_material_;

    // miniaudio 读回调: 从 MoeStreamReader 拉取解密后的编码数据
    static ma_result on_read(ma_decoder* pDecoder, void* pBufferOut,
                             size_t bytesToRead, size_t* pBytesRead);

    // miniaudio seek 回调: 委托给 MoeStreamReader::seek_bytes
    static ma_result on_seek(ma_decoder* pDecoder, ma_int64 byteOffset,
                             ma_seek_origin origin);

    // MoeHeader.audio_format (uint32_t) -> ma_encoding_format
    static ma_encoding_format _to_ma_encoding(uint32_t moe_fmt);

    // ma_format -> SDL_AudioFormat
    static SDL_AudioFormat _to_sdl_format(ma_format fmt);
};

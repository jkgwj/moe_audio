#pragma once
#include "audio_data/stream_audio_data.h"
#include "MoeSharedStreamReader.h"
#include "miniaudio.h"
#include <string>

// 共享密钥流式加密音频数据，继承 StreamAudioData
// 桥接 MoeSharedStreamReader（逐块解密，密钥由 AudioDataManager 统一管理）和 ma_decoder（解码）
// 与 MoeStreamAudioData 的区别：不派生密钥、不持有密码，密钥由上层传入
// 每次 Play 通过 clone() 创建独立实例，各有独立的文件句柄和解密状态
class MoeShareStreamAudioData : public StreamAudioData {
public:
    explicit MoeShareStreamAudioData(const std::string& file_path);
    ~MoeShareStreamAudioData() override;

    // 设置上层统一派生的解密密钥，open() 前必须调用
    void set_derived_key(const unsigned char key[crypto_secretstream_xchacha20poly1305_KEYBYTES]);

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

protected:
    MoeSharedStreamReader reader_;
    ma_decoder decoder_{};
    bool decoder_initialized_ = false;
    bool eof_ = false;

    SDL_AudioSpec output_spec_{};
    uint64_t total_pcm_frames_ = 0;

    std::string file_path_;

    // 上层传入的派生密钥，clone 时拷贝
    unsigned char derived_key_[crypto_secretstream_xchacha20poly1305_KEYBYTES];
    bool has_derived_key_ = false;

    // miniaudio 读回调: 从 MoeSharedStreamReader 拉取解密后的编码数据
    static ma_result on_read(ma_decoder* pDecoder, void* pBufferOut,
                             size_t bytesToRead, size_t* pBytesRead);

    // miniaudio seek 回调: 委托给 MoeSharedStreamReader::seek_bytes
    static ma_result on_seek(ma_decoder* pDecoder, ma_int64 byteOffset,
                             ma_seek_origin origin);

    // MoeHeader.audio_format (uint32_t) -> ma_encoding_format
    static ma_encoding_format _to_ma_encoding(uint32_t moe_fmt);

    // ma_format -> SDL_AudioFormat
    static SDL_AudioFormat _to_sdl_format(ma_format fmt);
};

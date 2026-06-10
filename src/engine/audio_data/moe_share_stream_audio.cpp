#include "audio_data/moe_share_stream_audio.h"
#include "LL_MOE_LOG.h"
#include <cstring>

MoeShareStreamAudioData::MoeShareStreamAudioData(const std::string& file_path)
    : file_path_(file_path) {
}

MoeShareStreamAudioData::~MoeShareStreamAudioData() {
    free();
    sodium_memzero(derived_key_, sizeof(derived_key_));
}

void MoeShareStreamAudioData::set_derived_key(
    const unsigned char key[crypto_secretstream_xchacha20poly1305_KEYBYTES]) {
    memcpy(derived_key_, key, crypto_secretstream_xchacha20poly1305_KEYBYTES);
    has_derived_key_ = true;
}

bool MoeShareStreamAudioData::open() {
    if (!has_derived_key_) {
        LL_MOE_CORE_ERROR("MoeShareStreamAudioData::open: 未设置派生密钥");
        return false;
    }

    bool ok = reader_.open(file_path_.c_str(), derived_key_);
    if (!ok) {
        LL_MOE_CORE_ERROR("MoeShareStreamAudioData::open: reader 打开失败 {}",
                          file_path_);
        return false;
    }

    const auto& header = reader_.header();
    if (header.original_size == 0) {
        LL_MOE_CORE_ERROR("MoeShareStreamAudioData::open: 文件原始大小为0");
        reader_.close();
        return false;
    }

    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
    config.encodingFormat = _to_ma_encoding(header.audio_format);

    ma_result result = ma_decoder_init(on_read, on_seek, this, &config, &decoder_);
    if (result != MA_SUCCESS) {
        LL_MOE_CORE_ERROR("MoeShareStreamAudioData::open: ma_decoder 初始化失败");
        reader_.close();
        return false;
    }
    decoder_initialized_ = true;

    ma_format out_fmt;
    ma_uint32 out_ch, out_sr;
    ma_data_source_get_data_format(&decoder_, &out_fmt, &out_ch, &out_sr,
                                   nullptr, 0);
    output_spec_.freq     = static_cast<int>(out_sr);
    output_spec_.channels = static_cast<int>(out_ch);
    output_spec_.format   = _to_sdl_format(out_fmt);

    ma_uint64 total = 0;
    ma_decoder_get_length_in_pcm_frames(&decoder_, &total);
    total_pcm_frames_ = total;

    eof_ = false;
    current_frame_.store(0);

    LL_MOE_CORE_DEBUG("MoeShareStreamAudioData::open: 成功 {}Hz {}ch, {} frames",
                      out_sr, out_ch, total);
    return true;
}

void MoeShareStreamAudioData::close() {
    if (decoder_initialized_) {
        ma_decoder_uninit(&decoder_);
        decoder_initialized_ = false;
    }
    reader_.close();
    eof_ = false;
    current_frame_.store(0);
}

bool MoeShareStreamAudioData::is_eof() const {
    return eof_;
}

int64_t MoeShareStreamAudioData::seek_frame(uint64_t frame) {
    if (frame != 0) return -1;

    if (decoder_initialized_) {
        ma_decoder_uninit(&decoder_);
        decoder_initialized_ = false;
    }

    if (!reader_.reset()) {
        LL_MOE_CORE_ERROR("MoeShareStreamAudioData::seek_frame: reader reset 失败");
        return -1;
    }

    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
    config.encodingFormat = _to_ma_encoding(reader_.header().audio_format);

    ma_result result = ma_decoder_init(on_read, on_seek, this, &config, &decoder_);
    if (result != MA_SUCCESS) {
        LL_MOE_CORE_ERROR("MoeShareStreamAudioData::seek_frame: 重新初始化 decoder 失败");
        return -1;
    }
    decoder_initialized_ = true;
    eof_ = false;
    current_frame_.store(0);
    return 0;
}

std::unique_ptr<StreamAudioData> MoeShareStreamAudioData::clone() const {
    auto copy = std::make_unique<MoeShareStreamAudioData>(file_path_);
    memcpy(copy->derived_key_, this->derived_key_, sizeof(derived_key_));
    copy->has_derived_key_ = this->has_derived_key_;
    return copy;
}

SDL_AudioSpec MoeShareStreamAudioData::get_audio_spec() const {
    return output_spec_;
}

uint64_t MoeShareStreamAudioData::get_total_frames() const {
    return total_pcm_frames_;
}

uint64_t MoeShareStreamAudioData::read_frames(void* buffer, uint64_t frame_count,
                                               uint64_t /*start_frame*/) {
    if (!decoder_initialized_ || eof_) return 0;

    ma_uint64 frames_read = 0;
    ma_result result = ma_decoder_read_pcm_frames(&decoder_, buffer,
                                                   frame_count, &frames_read);

    if (result == MA_AT_END) {
        eof_ = true;
    } else if (result != MA_SUCCESS) {
        LL_MOE_CORE_ERROR("MoeShareStreamAudioData::read_frames: 解码失败");
        return 0;
    }

    current_frame_.fetch_add(frames_read);
    return frames_read;
}

bool MoeShareStreamAudioData::is_valid() const {
    return true;
}

int MoeShareStreamAudioData::get_duration_ms() const {
    return frames_to_ms(total_pcm_frames_);
}

void MoeShareStreamAudioData::free() {
    close();
}

// miniaudio 回调: 从 MoeSharedStreamReader 拉取解密后的编码数据

ma_result MoeShareStreamAudioData::on_read(ma_decoder* pDecoder, void* pBufferOut,
                                            size_t bytesToRead, size_t* pBytesRead) {
    auto* self = static_cast<MoeShareStreamAudioData*>(pDecoder->pUserData);
    size_t n = self->reader_.read_bytes(pBufferOut, bytesToRead);
    *pBytesRead = n;

    if (n == 0) {
        if (self->reader_.is_eof()) return MA_AT_END;
        if (self->reader_.error() != MoeSharedStreamReader::Error::None)
            return MA_ERROR;
    }
    return MA_SUCCESS;
}

ma_result MoeShareStreamAudioData::on_seek(ma_decoder* pDecoder, ma_int64 byteOffset,
                                            ma_seek_origin origin) {
    auto* self = static_cast<MoeShareStreamAudioData*>(pDecoder->pUserData);
    int reader_origin;
    switch (origin) {
    case ma_seek_origin_start:   reader_origin = 0; break;
    case ma_seek_origin_current: reader_origin = 1; break;
    case ma_seek_origin_end:     reader_origin = 2; break;
    default:                     return MA_ERROR;
    }
    return self->reader_.seek_bytes(byteOffset, reader_origin)
           ? MA_SUCCESS : MA_ERROR;
}

ma_encoding_format MoeShareStreamAudioData::_to_ma_encoding(uint32_t moe_fmt) {
    return static_cast<ma_encoding_format>(moe_fmt);
}

SDL_AudioFormat MoeShareStreamAudioData::_to_sdl_format(ma_format fmt) {
    switch (fmt) {
    case ma_format_f32: return SDL_AUDIO_F32;
    case ma_format_s16: return SDL_AUDIO_S16;
    case ma_format_s32: return SDL_AUDIO_S32;
    case ma_format_u8:  return SDL_AUDIO_U8;
    default:            return SDL_AUDIO_F32;
    }
}

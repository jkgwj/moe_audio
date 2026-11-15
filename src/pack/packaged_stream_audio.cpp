// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "pack/packaged_stream_audio.h"
#include "core/audio_config.h"
#include "LL_MOE_LOG.h"
#include <chrono>

PackagedStreamAudioData::PackagedStreamAudioData(const std::string& file_path,
                                                 const std::string& credential,
                                                 std::shared_ptr<IPackProvider> provider)
    : file_path_(file_path), credential_(credential), provider_(std::move(provider)) {
}

PackagedStreamAudioData::~PackagedStreamAudioData() {
    free();
}

bool PackagedStreamAudioData::open(int target_rate) {
    target_rate_ = target_rate;

    if (!provider_) {
        LL_MOE_CORE_ERROR("PackagedStreamAudioData::open: 无有效 provider");
        return false;
    }

    reader_ = provider_->create_reader();
    if (!reader_) {
        LL_MOE_CORE_ERROR("PackagedStreamAudioData::open: 创建 reader 失败 {}", file_path_);
        return false;
    }

    MOE_PackResult result = reader_->open(file_path_.c_str(),
        credential_.empty() ? "" : credential_.c_str());
    if (result != MOE_PackResult::Ok) {
        LL_MOE_CORE_ERROR("PackagedStreamAudioData::open: reader 打开失败 {} (错误码 {})",
                          file_path_, static_cast<int>(result));
        reader_->close();
        reader_.reset();
        return false;
    }

    MOE_PackMetadata meta = reader_->metadata();
    if (meta.plaintext_size == 0) {
        LL_MOE_CORE_ERROR("PackagedStreamAudioData::open: 明文数据为空 {}", file_path_);
        reader_->close();
        reader_.reset();
        return false;
    }

    if (!init_decoder()) {
        reader_->close();
        reader_.reset();
        return false;
    }

    eof_ = false;
    current_frame_.store(0);

    LL_MOE_CORE_DEBUG("PackagedStreamAudioData::open: 成功 {}，{} frames",
                      file_path_, total_pcm_frames_);
    return true;
}

bool PackagedStreamAudioData::init_decoder() {
    // target_rate_ 非 0 时解码器内部重采样到该率（帧口径统一为输出率）
    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, target_rate_);
    config.encodingFormat = _to_ma_encoding(reader_->metadata().encoding);

    ma_result result = ma_decoder_init(on_read, on_seek, this, &config, &decoder_);
    if (result != MA_SUCCESS) {
        LL_MOE_CORE_ERROR("PackagedStreamAudioData::init_decoder: ma_decoder 初始化失败");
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
    return true;
}

void PackagedStreamAudioData::close() {
    if (decoder_initialized_) {
        ma_decoder_uninit(&decoder_);
        decoder_initialized_ = false;
    }
    if (reader_) {
        reader_->close();

#ifndef NDEBUG
        // Debug 构建的耗时检测：填充线程中的 read_bytes 超过 1ms 时给出告警
        // （这是诊断信息，不是故障；告警延迟到 close() 统一输出）
        uint64_t worst_ms = worst_read_ns_ / 1000000;
        if (worst_ms > MoeAudioCfg::READ_WATCHDOG_MS) {
            LL_MOE_CORE_WARN(
                "PackagedStreamAudioData: reader read_bytes 最长耗时 {}ms，"
                "超过 1ms 实时预算，请检查格式 '{}' 的 reader 实现",
                worst_ms, provider_ ? provider_->format_id() : "<null>");
        }
#endif

        reader_.reset();
    }
    eof_ = false;
    current_frame_.store(0);
}

bool PackagedStreamAudioData::is_eof() const {
    return eof_;
}

int64_t PackagedStreamAudioData::seek_frame(uint64_t frame) {
    if (frame != 0) return -1;

    if (decoder_initialized_) {
        ma_decoder_uninit(&decoder_);
        decoder_initialized_ = false;
    }

    if (!reader_ || !reader_->reset()) {
        LL_MOE_CORE_ERROR("PackagedStreamAudioData::seek_frame: reader reset 失败");
        return -1;
    }

    if (!init_decoder()) {
        return -1;
    }

    eof_ = false;
    current_frame_.store(0);
    return 0;
}

std::unique_ptr<StreamAudioData> PackagedStreamAudioData::clone() const {
    return std::make_unique<PackagedStreamAudioData>(file_path_, credential_, provider_);
}

SDL_AudioSpec PackagedStreamAudioData::get_audio_spec() const {
    return output_spec_;
}

uint64_t PackagedStreamAudioData::get_total_frames() const {
    return total_pcm_frames_;
}

uint64_t PackagedStreamAudioData::read_frames(void* buffer, uint64_t frame_count,
                                              uint64_t /*start_frame*/) {
    if (!decoder_initialized_ || eof_) return 0;

    ma_uint64 frames_read = 0;
    ma_result result = ma_decoder_read_pcm_frames(&decoder_, buffer,
                                                  frame_count, &frames_read);

    if (result == MA_AT_END) {
        eof_ = true;
    } else if (result != MA_SUCCESS) {
        LL_MOE_CORE_ERROR("PackagedStreamAudioData::read_frames: 解码失败");
        return 0;
    }

    current_frame_.fetch_add(frames_read);
    return frames_read;
}

bool PackagedStreamAudioData::is_valid() const {
    return true;
}

int PackagedStreamAudioData::get_duration_ms() const {
    return frames_to_ms(total_pcm_frames_);
}

void PackagedStreamAudioData::free() {
    close();
}

// miniaudio 回调: 从 IPackStreamReader 拉取解密后的明文字节

ma_result PackagedStreamAudioData::on_read(ma_decoder* pDecoder, void* pBufferOut,
                                           size_t bytesToRead, size_t* pBytesRead) {
    auto* self = static_cast<PackagedStreamAudioData*>(pDecoder->pUserData);

#ifndef NDEBUG
    auto t0 = std::chrono::steady_clock::now();
#endif

    size_t n = self->reader_->read_bytes(pBufferOut, bytesToRead);
    *pBytesRead = n;

#ifndef NDEBUG
    uint64_t ns = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - t0).count());
    if (ns > self->worst_read_ns_) {
        self->worst_read_ns_ = ns;
    }
#endif

    if (n == 0) {
        if (self->reader_->is_eof()) return MA_AT_END;
        if (self->reader_->last_error() != MOE_PackResult::Ok) return MA_ERROR;
    }
    return MA_SUCCESS;
}

ma_result PackagedStreamAudioData::on_seek(ma_decoder* pDecoder, ma_int64 byteOffset,
                                           ma_seek_origin origin) {
    auto* self = static_cast<PackagedStreamAudioData*>(pDecoder->pUserData);
    int reader_origin;
    switch (origin) {
    case ma_seek_origin_start:   reader_origin = 0; break;
    case ma_seek_origin_current: reader_origin = 1; break;
    case ma_seek_origin_end:      reader_origin = 2; break;
    default:                      return MA_ERROR;
    }
    return self->reader_->seek_bytes(byteOffset, reader_origin)
           ? MA_SUCCESS : MA_ERROR;
}

ma_encoding_format PackagedStreamAudioData::_to_ma_encoding(MOE_PackEncoding enc) {
    switch (enc) {
    case MOE_PackEncoding::Wav:    return ma_encoding_format_wav;
    case MOE_PackEncoding::Flac:   return ma_encoding_format_flac;
    case MOE_PackEncoding::Mp3:    return ma_encoding_format_mp3;
    case MOE_PackEncoding::Vorbis: return ma_encoding_format_vorbis;
    case MOE_PackEncoding::Unknown:
    default:                       return ma_encoding_format_unknown;
    }
}

SDL_AudioFormat PackagedStreamAudioData::_to_sdl_format(ma_format fmt) {
    switch (fmt) {
    case ma_format_f32: return SDL_AUDIO_F32;
    case ma_format_s16: return SDL_AUDIO_S16;
    case ma_format_s32: return SDL_AUDIO_S32;
    case ma_format_u8:  return SDL_AUDIO_U8;
    default:            return SDL_AUDIO_F32;
    }
}

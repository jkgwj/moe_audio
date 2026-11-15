// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "data/sources/file_stream_audio.h"
#include "LL_MOE_LOG.h"

FileStreamAudio::FileStreamAudio(const std::string& file_path)
    : file_path_(file_path) {
}

FileStreamAudio::~FileStreamAudio() {
    free();
}

bool FileStreamAudio::open(int target_rate) {
    // target_rate 非 0 时解码器内部重采样到该率（帧口径统一为输出率，
    // total_frames/seek/position 均按输出采样率的帧计算，与 miniaudio 解码器的格式约定一致）
    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, target_rate);

    ma_result result = ma_decoder_init_file(file_path_.c_str(), &config, &decoder_);
    if (result != MA_SUCCESS) {
        LL_MOE_CORE_ERROR("FileStreamAudio::open: ma_decoder 初始化失败 {}",
                          file_path_);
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

    LL_MOE_CORE_DEBUG("FileStreamAudio::open: {} {}Hz {}ch, {} frames",
                      file_path_, out_sr, out_ch, total);
    return true;
}

void FileStreamAudio::close() {
    if (decoder_initialized_) {
        ma_decoder_uninit(&decoder_);
        decoder_initialized_ = false;
    }
    eof_ = false;
    current_frame_.store(0);
}

bool FileStreamAudio::is_eof() const {
    return eof_;
}

int64_t FileStreamAudio::seek_frame(uint64_t frame) {
    if (!decoder_initialized_) return -1;

    ma_result result = ma_decoder_seek_to_pcm_frame(&decoder_, frame);
    if (result != MA_SUCCESS) {
        LL_MOE_CORE_ERROR("FileStreamAudio::seek_frame: seek 失败");
        return -1;
    }
    eof_ = false;
    current_frame_.store(frame);
    return static_cast<int64_t>(frame);
}

std::unique_ptr<StreamAudioData> FileStreamAudio::clone() const {
    return std::make_unique<FileStreamAudio>(file_path_);
}

SDL_AudioSpec FileStreamAudio::get_audio_spec() const {
    return output_spec_;
}

uint64_t FileStreamAudio::get_total_frames() const {
    return total_pcm_frames_;
}

uint64_t FileStreamAudio::read_frames(void* buffer, uint64_t frame_count,
                                    uint64_t /*start_frame*/) {
    if (!decoder_initialized_ || eof_) return 0;

    ma_uint64 frames_read = 0;
    ma_result result = ma_decoder_read_pcm_frames(&decoder_, buffer,
                                                   frame_count, &frames_read);

    if (result == MA_AT_END) {
        eof_ = true;
    } else if (result != MA_SUCCESS) {
        LL_MOE_CORE_ERROR("FileStreamAudio::read_frames: 解码失败");
        return 0;
    }

    current_frame_.fetch_add(frames_read);
    return frames_read;
}

bool FileStreamAudio::is_valid() const {
    return true;
}

int FileStreamAudio::get_duration_ms() const {
    return frames_to_ms(total_pcm_frames_);
}

void FileStreamAudio::free() {
    close();
}

SDL_AudioFormat FileStreamAudio::_to_sdl_format(ma_format fmt) {
    switch (fmt) {
    case ma_format_f32: return SDL_AUDIO_F32;
    case ma_format_s16: return SDL_AUDIO_S16;
    case ma_format_s32: return SDL_AUDIO_S32;
    case ma_format_u8:  return SDL_AUDIO_U8;
    default:            return SDL_AUDIO_F32;
    }
}

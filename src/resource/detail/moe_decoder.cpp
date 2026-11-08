// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "miniaudio.h"
#include "resource/detail/moe_decoder.h"
#include "LL_MOE_LOG.h"
#include <cstdlib>

int MOE_Decoder::_to_ma_format(MOE_AudioFormat format) {
    switch (format) {
    case MOE_AudioFormat::F32: return ma_format_f32;
    case MOE_AudioFormat::S16: return ma_format_s16;
    case MOE_AudioFormat::S32: return ma_format_s32;
    }
    return ma_format_f32;
}

unsigned char* MOE_Decoder::decode(const unsigned char* data, int data_size,
                                    int& out_size, AudioDecodeInfo& out_info) {
    return decode_ex(data, data_size, out_size, out_info, MOE_AudioFormat::F32);
}

unsigned char* MOE_Decoder::decode_ex(const unsigned char* data, int data_size,
                                       int& out_size, AudioDecodeInfo& out_info,
                                       MOE_AudioFormat target_format) {
    out_size = 0;
    if (!data || data_size <= 0) {
        LL_MOE_ERROR("MOE_Decoder::decode_ex: 输入数据无效");
        return nullptr;
    }

    ma_decoder decoder;
    int ma_target = _to_ma_format(target_format);
    ma_decoder_config config = ma_decoder_config_init((ma_format)ma_target, 0, 0);

    ma_result result = ma_decoder_init_memory(data, (size_t)data_size, &config, &decoder);
    if (result != MA_SUCCESS) {
        LL_MOE_ERROR("MOE_Decoder::decode_ex: 解码器初始化失败");
        return nullptr;
    }

    ma_format output_format;
    ma_uint32 channels;
    ma_uint32 sample_rate;
    ma_data_source_get_data_format(&decoder, &output_format, &channels, &sample_rate, nullptr, 0);

    ma_uint64 total_frames = 0;
    ma_decoder_get_length_in_pcm_frames(&decoder, &total_frames);
    if (total_frames == 0) {
        LL_MOE_ERROR("MOE_Decoder::decode_ex: 音频数据为空");
        ma_decoder_uninit(&decoder);
        return nullptr;
    }

    int bytes_per_sample = (int)ma_get_bytes_per_sample(output_format);
    size_t buffer_size = (size_t)(total_frames * channels * bytes_per_sample);
    unsigned char* pcm_data = (unsigned char*)malloc(buffer_size);
    if (!pcm_data) {
        LL_MOE_ERROR("MOE_Decoder::decode_ex: PCM缓冲区分配失败");
        ma_decoder_uninit(&decoder);
        return nullptr;
    }

    ma_uint64 frames_read = 0;
    result = ma_decoder_read_pcm_frames(&decoder, pcm_data, total_frames, &frames_read);
    ma_decoder_uninit(&decoder);

    if (result != MA_SUCCESS || frames_read == 0) {
        LL_MOE_ERROR("MOE_Decoder::decode_ex: PCM帧读取失败");
        free(pcm_data);
        return nullptr;
    }

    out_size = (int)(frames_read * channels * bytes_per_sample);
    out_info.sample_rate = (int)sample_rate;
    out_info.channels = (int)channels;

    return pcm_data;
}

unsigned char* MOE_Decoder::decode_from_file(const std::string& file_path,
                                              int& out_size, AudioDecodeInfo& out_info) {
    return decode_from_file_ex(file_path, out_size, out_info, MOE_AudioFormat::F32);
}

unsigned char* MOE_Decoder::decode_from_file_ex(const std::string& file_path,
                                                 int& out_size, AudioDecodeInfo& out_info,
                                                 MOE_AudioFormat target_format) {
    out_size = 0;
    if (file_path.empty()) {
        LL_MOE_ERROR("MOE_Decoder::decode_from_file_ex: 文件路径为空");
        return nullptr;
    }

    ma_decoder decoder;
    int ma_target = _to_ma_format(target_format);
    ma_decoder_config config = ma_decoder_config_init((ma_format)ma_target, 0, 0);

    ma_result result = ma_decoder_init_file(file_path.c_str(), &config, &decoder);
    if (result != MA_SUCCESS) {
        LL_MOE_ERROR("MOE_Decoder::decode_from_file_ex: 无法打开文件 {}", file_path);
        return nullptr;
    }

    ma_format output_format;
    ma_uint32 channels;
    ma_uint32 sample_rate;
    ma_data_source_get_data_format(&decoder, &output_format, &channels, &sample_rate, nullptr, 0);

    ma_uint64 total_frames = 0;
    ma_decoder_get_length_in_pcm_frames(&decoder, &total_frames);
    if (total_frames == 0) {
        LL_MOE_ERROR("MOE_Decoder::decode_from_file_ex: 音频数据为空");
        ma_decoder_uninit(&decoder);
        return nullptr;
    }

    int bytes_per_sample = (int)ma_get_bytes_per_sample(output_format);
    size_t buffer_size = (size_t)(total_frames * channels * bytes_per_sample);
    unsigned char* pcm_data = (unsigned char*)malloc(buffer_size);
    if (!pcm_data) {
        LL_MOE_ERROR("MOE_Decoder::decode_from_file_ex: PCM缓冲区分配失败");
        ma_decoder_uninit(&decoder);
        return nullptr;
    }

    ma_uint64 frames_read = 0;
    result = ma_decoder_read_pcm_frames(&decoder, pcm_data, total_frames, &frames_read);
    ma_decoder_uninit(&decoder);

    if (result != MA_SUCCESS || frames_read == 0) {
        LL_MOE_ERROR("MOE_Decoder::decode_from_file_ex: PCM帧读取失败");
        free(pcm_data);
        return nullptr;
    }

    out_size = (int)(frames_read * channels * bytes_per_sample);
    out_info.sample_rate = (int)sample_rate;
    out_info.channels = (int)channels;

    return pcm_data;
}

/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include <string>

// ========================================================================
// MOE_AudioFormat — 资源加载目标PCM格式枚举
//
// 定义音频解码后输出的采样数据格式，与 SDL 音频格式一一对应，
// F32 为引擎默认输出格式。
// ========================================================================
enum class MOE_AudioFormat {
    F32,  ///< 32 位浮点采样，对应 SDL_AUDIO_F32（引擎默认格式）
    S16,  ///< 16 位整型采样，对应 SDL_AUDIO_S16
    S32,  ///< 32 位整型采样，对应 SDL_AUDIO_S32
};

// ========================================================================
// AudioDecodeInfo — 音频解码输出信息结构体
//
// 存储音频解码完成后得到的基础参数，包含采样率、声道数，
// 作为解码接口的出参对外返回。
// ========================================================================
struct AudioDecodeInfo {
    int sample_rate = 0;  ///< 音频采样率（Hz）
    int channels = 0;     ///< 音频声道数量
};

// ========================================================================
// MOE_Decoder — 基于 miniaudio 的音频解码工具类
//
// 纯静态工具类，所有功能通过静态方法提供，禁止实例化、拷贝与赋值。
// 支持内存数据解码与本地未加密音频文件解码，可指定目标 PCM 格式；
// 解码返回的内存由 malloc 分配，调用方必须手动调用 free 释放。
// ========================================================================
class MOE_Decoder {
public:
    /**
     * @brief 从内存编码数据解码为PCM音频，默认输出 F32 格式
     * @param data 待解码的编码音频数据指针
     * @param data_size 原始编码数据总字节大小
     * @param out_size [out] PCM 数据的总字节大小
     * @param out_info [out] 解码后的采样率与声道数
     * @return malloc 分配的PCM数据指针，调用者负责释放；解码失败返回 nullptr
     */
    static unsigned char* decode(const unsigned char* data, int data_size,
        int& out_size, AudioDecodeInfo& out_info);

    /**
     * @brief 从内存编码数据解码，可指定目标PCM输出格式
     * @param data 待解码的编码音频数据指针
     * @param data_size 原始编码数据总字节大小
     * @param out_size [out] PCM 数据的总字节大小
     * @param out_info [out] 解码后的采样率与声道数
     * @param target_format 目标PCM输出格式
     * @return malloc 分配的PCM数据指针，调用者负责释放；解码失败返回 nullptr
     */
    static unsigned char* decode_ex(const unsigned char* data, int data_size,
        int& out_size, AudioDecodeInfo& out_info,
        MOE_AudioFormat target_format);

    /**
     * @brief 直接从本地裸音频文件解码，默认输出 F32 格式
     * 仅支持无加密的原始音频文件
     * @param file_path 音频文件完整路径
     * @param out_size [out] PCM 数据的总字节大小
     * @param out_info [out] 解码后的采样率与声道数
     * @return malloc 分配的PCM数据指针，调用者负责释放；解码失败返回 nullptr
     */
    static unsigned char* decode_from_file(const std::string& file_path,
        int& out_size, AudioDecodeInfo& out_info);

    /**
     * @brief 直接从本地裸音频文件解码，可指定目标PCM输出格式
     * 仅支持无加密的原始音频文件
     * @param file_path 音频文件完整路径
     * @param out_size [out] PCM 数据的总字节大小
     * @param out_info [out] 解码后的采样率与声道数
     * @param target_format 目标PCM输出格式
     * @return malloc 分配的PCM数据指针，调用者负责释放；解码失败返回 nullptr
     */
    static unsigned char* decode_from_file_ex(const std::string& file_path,
        int& out_size, AudioDecodeInfo& out_info,
        MOE_AudioFormat target_format);

private:
    /**
     * @brief 禁用默认构造，纯静态类不可实例化
     */
    MOE_Decoder() = delete;

    /**
     * @brief 禁用析构
     */
    ~MOE_Decoder() = delete;

    /**
     * @brief 禁用拷贝构造
     */
    MOE_Decoder(const MOE_Decoder&) = delete;

    /**
     * @brief 禁用赋值运算符重载
     */
    MOE_Decoder& operator=(const MOE_Decoder&) = delete;

    /**
     * @brief 内部格式转换：将自定义音频格式枚举转为 miniaudio 原生格式标识
     * @param format 自定义目标PCM格式
     * @return miniaudio 对应的格式整型标识
     */
    static int _to_ma_format(MOE_AudioFormat format);
};
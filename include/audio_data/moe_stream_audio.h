#pragma once
#include "audio_data/stream_audio_data.h"
#include "MoeStreamReader.h"
#include "miniaudio.h"
#include <string>

// ========================================================================
// MoeStreamAudioData — 内置密码的流式加密音频
//
// 继承自 StreamAudioData，整合 MoeStreamReader 分块解密模块
// 与 miniaudio 音频解码器，实现加密音频流式读取与解码播放。
// 内置原始密码，支持通过 Argon2id 预派生密钥并缓存，克隆实例可直接复用。
// 每次播放调用 clone() 生成独立实例，各实例拥有专属文件句柄与解密状态，相互隔离。
// ========================================================================
class MoeStreamAudioData : public StreamAudioData {
public:
    /**
     * @brief 构造加密流式音频对象
     * @param file_path 加密音频文件路径
     * @param password 音频解密原始密码
     */
    MoeStreamAudioData(const std::string& file_path, const std::string& password);

    /**
     * @brief 析构对象，关闭解码器与解密读取器，释放全部资源
     */
    ~MoeStreamAudioData() override;

    /**
     * @brief 预执行密钥派生
     * 基于内置密码通过 Argon2id 算法生成密钥并缓存，后续克隆实例可直接复用，
     * 建议由资源管理器在原型创建完成后主动调用
     * @return 密钥派生成功返回 true，失败返回 false
     */
    bool prepare_key();

    /**
     * @brief 打开音频流，初始化解密读取器与音频解码器
     * @return 打开成功返回 true，失败返回 false
     */
    bool open() override;

    /**
     * @brief 关闭音频流，重置解码器与解密状态
     */
    void close() override;

    /**
     * @brief 判断音频流是否读取至末尾
     * @return 已到达文件末尾返回 true，否则返回 false
     */
    bool is_eof() const override;

    /**
     * @brief 定位到指定音频帧位置
     * @param frame 目标帧索引
     * @return 实际跳转至的帧编号，负数代表跳转失败
     */
    int64_t seek_frame(uint64_t frame) override;

    /**
     * @brief 克隆当前音频实例，复制密钥与配置，生成独立的解密解码流
     * @return 新的流式音频对象独占指针
     */
    std::unique_ptr<StreamAudioData> clone() const override;

    /**
     * @brief 获取音频输出格式配置信息
     * @return SDL 音频规格结构体
     */
    SDL_AudioSpec get_audio_spec() const override;

    /**
     * @brief 获取音频完整 PCM 总帧数
     * @return 音频总帧数
     */
    uint64_t get_total_frames() const override;

    /**
     * @brief 读取指定数量音频帧到目标缓冲区
     * @param buffer 接收音频数据的目标缓冲区
     * @param frame_count 需要读取的帧数量
     * @param start_frame 读取起始帧位置
     * @return 实际成功读取的帧数量
     */
    uint64_t read_frames(void* buffer, uint64_t frame_count,
        uint64_t start_frame = 0) override;

    /**
     * @brief 校验当前音频实例是否有效可用
     * @return 实例正常可用返回 true，否则返回 false
     */
    bool is_valid() const override;

    /**
     * @brief 获取音频总播放时长，单位毫秒
     * @return 音频时长(ms)
     */
    int get_duration_ms() const override;

    /**
     * @brief 释放音频、解密、解码相关全部资源
     */
    void free() override;

private:
    MoeStreamReader       reader_;                // 加密流分块解密读取器
    ma_decoder            decoder_{};             // miniaudio 音频解码器
    bool                  decoder_initialized_ = false; // 解码器初始化标记
    bool                  eof_ = false;           // 音频流结束标记

    SDL_AudioSpec         output_spec_{};         // 音频输出规格配置
    uint64_t              total_pcm_frames_ = 0;  // 音频总PCM帧数

    std::string           file_path_;             // 加密音频文件路径
    std::string           password_;              // 音频解密原始密码

    MoeKeyMaterial        key_material_;          // 预派生密钥缓存，克隆时同步拷贝

    /**
     * @brief miniaudio 数据读取回调
     * 从解密读取器获取解密后的原始编码音频数据
     * @param pDecoder miniaudio 解码器实例指针
     * @param pBufferOut 数据输出缓冲区
     * @param bytesToRead 期望读取的字节数
     * @param pBytesRead 实际读取的字节数输出
     * @return 回调执行状态码
     */
    static ma_result on_read(ma_decoder* pDecoder, void* pBufferOut,
        size_t bytesToRead, size_t* pBytesRead);

    /**
     * @brief miniaudio 字节寻址回调
     * 委托解密读取器实现字节级跳转定位
     * @param pDecoder miniaudio 解码器实例指针
     * @param byteOffset 字节偏移量
     * @param origin 寻址基准位置
     * @return 回调执行状态码
     */
    static ma_result on_seek(ma_decoder* pDecoder, ma_int64 byteOffset,
        ma_seek_origin origin);

    /**
     * @brief 将自定义音频格式标识转换为 miniaudio 编码格式
     * @param moe_fmt 自定义音频格式枚举值
     * @return 对应 miniaudio 编码格式
     */
    static ma_encoding_format _to_ma_encoding(uint32_t moe_fmt);

    /**
     * @brief 将 miniaudio 采样格式转换为 SDL 音频格式
     * @param fmt miniaudio 采样格式枚举值
     * @return 对应 SDL 音频格式
     */
    static SDL_AudioFormat _to_sdl_format(ma_format fmt);
};
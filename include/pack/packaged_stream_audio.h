/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "data/stream_audio_data.h"
#include "pack/pack_provider.h"
#include "miniaudio.h"
#include <memory>
#include <string>

// ========================================================================
// PackagedStreamAudioData — 封包流式音频（通用）
//
// 基于 StreamAudioData 实现，整合 IPackStreamReader 字节流解包接口
// 与 miniaudio 解码器：provider 提供解密后的明文字节流，miniaudio
// 通过 on_read/on_seek 回调流式解码为 PCM。
//
// 对象生命周期：资源管理器持有原型实例，每次播放由引擎 clone() 生成
// 独立实例（独立 reader 与解码状态）；共享所有权持有 provider 的
// shared_ptr，provider 存活期覆盖本对象存活期，无需关心释放顺序。
//
// 线程约束：open()/close() 由非音频线程调用（命令线程或同步通道接口的
// 调用线程）；read_frames 内部调用 reader 的 read_bytes/seek_bytes，
// 由填充线程执行。读取与解密不在音频线程上，阻塞只会拖慢预取，
// 不会直接造成音频回调超时（线程要求见 pack_provider.h）。
// ========================================================================
class PackagedStreamAudioData : public StreamAudioData {
public:
    /**
     * @brief 构造封包流式音频对象
     * @param file_path 封包文件路径（真实文件系统绝对路径）
     * @param credential 解包口令，语义由 provider 定义，可为空
     * @param provider 封包格式提供者（共享所有权）
     */
    PackagedStreamAudioData(const std::string& file_path,
                            const std::string& credential,
                            std::shared_ptr<IPackProvider> provider);

    /**
     * @brief 析构对象，关闭解码器与字节流读取器，释放全部资源
     */
    ~PackagedStreamAudioData() override;

    /**
     * @brief 打开音频流：创建 reader → 打开封包 → 初始化解码器
     * @param target_rate 目标输出采样率(Hz)，0 = 按源率输出（不重采样）
     * @return 打开成功返回 true，失败返回 false
     */
    bool open(int target_rate = 0) override;

    /**
     * @brief 关闭音频流，关闭解码器与读取器并复位状态
     */
    void close() override;

    /**
     * @brief 判断音频流是否读取至末尾
     * @return 已到达末尾返回 true，否则返回 false
     */
    bool is_eof() const override;

    /**
     * @brief 定位到指定音频帧位置
     * @note 当前仅支持定位到第 0 帧（重置流），其余返回 -1
     * @param frame 目标帧索引
     * @return 成功返回实际帧编号，失败返回 -1
     */
    int64_t seek_frame(uint64_t frame) override;

    /**
     * @brief 克隆当前实例，生成拥有独立读取状态的新对象
     * @return 新的流式音频对象独占指针
     * @note 克隆只复制配置，不打开文件；reader 在 open() 时创建，
     *       密钥派生由 provider 内部缓存去重，克隆无需拷贝密钥材料
     */
    std::unique_ptr<StreamAudioData> clone() const override;

    /**
     * @brief 获取音频输出格式配置信息
     * @return SDL 音频规格结构体
     */
    SDL_AudioSpec get_audio_spec() const override;

    /**
     * @brief 获取音频完整 PCM 总帧数
     * @return 音频总帧数，未知返回 0
     */
    uint64_t get_total_frames() const override;

    /**
     * @brief 顺序读取音频帧到目标缓冲区
     * @param buffer 接收音频数据的目标缓冲区
     * @param frame_count 需要读取的帧数量
     * @param start_frame 起始帧位置（流式忽略）
     * @return 实际成功读取的帧数量
     */
    uint64_t read_frames(void* buffer, uint64_t frame_count,
        uint64_t start_frame = 0) override;

    /**
     * @brief 校验当前音频实例是否有效可用
     * @note 与流式数据语义一致恒返回 true；真实错误在 open() 暴露
     */
    bool is_valid() const override;

    /**
     * @brief 获取音频总播放时长，单位毫秒
     * @return 音频时长(ms)，未知返回 0
     */
    int get_duration_ms() const override;

    /**
     * @brief 释放音频、解包、解码相关全部资源
     */
    void free() override;

private:
    std::string                file_path_;    ///< 封包文件路径
    std::string                credential_;   ///< 解包口令
    std::shared_ptr<IPackProvider> provider_; ///< 封包格式提供者（共享所有权）

    std::unique_ptr<IPackStreamReader> reader_;  ///< 明文字节流读取器（open 时创建）
    ma_decoder                 decoder_{};       ///< miniaudio 解码器
    bool                       decoder_initialized_ = false; ///< 解码器初始化标记
    bool                       eof_ = false;                 ///< 音频流结束标记

    SDL_AudioSpec              output_spec_{};               ///< 音频输出规格
    uint64_t                   total_pcm_frames_ = 0;        ///< 音频总 PCM 帧数
    int                        target_rate_ = 0;              ///< 解码器输出采样率（open 时固定，seek 重初始化复用）

#ifndef NDEBUG
    // Debug 构建的耗时检测：记录 read_bytes 的最长耗时（纳秒）。
    // 读取路径不直接打日志，close() 时统一上报。
    uint64_t worst_read_ns_ = 0;
#endif

    /**
     * @brief miniaudio 数据读取回调，从 reader 拉取明文字节
     */
    static ma_result on_read(ma_decoder* pDecoder, void* pBufferOut,
        size_t bytesToRead, size_t* pBytesRead);

    /**
     * @brief miniaudio 字节寻址回调，委托 reader 实现
     */
    static ma_result on_seek(ma_decoder* pDecoder, ma_int64 byteOffset,
        ma_seek_origin origin);

    /**
     * @brief 初始化 miniaudio 解码器（open/seek_frame 共用）
     * @return 成功返回 true
     */
    bool init_decoder();

    /**
     * @brief 封包编码枚举转换为 miniaudio 编码格式
     */
    static ma_encoding_format _to_ma_encoding(MOE_PackEncoding enc);

    /**
     * @brief miniaudio 采样格式转换为 SDL 音频格式
     */
    static SDL_AudioFormat _to_sdl_format(ma_format fmt);
};

/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>

// ========================================================================
// pack_provider.h — 封包格式抽象接口
//
// 音频引擎与"封包/加密容器"之间的唯一接缝。引擎通过本接口获取两种服务：
//   ① 全量解包到内存（unpack_to_memory，适合小音效的内存 PCM 加载）
//   ② 可随机寻址的明文字节流（IPackStreamReader，适合长音频流式播放）
// 密钥派生、分块解密、压缩、完整性校验等全部属于格式实现内部，
// 引擎不持有任何加密知识。
//
// 接入新的封包格式（moe / pak / xp3 / 自定义加密……）只需：
//   1. 实现 IPackStreamReader（核心工作：字节流 + 解密逻辑）
//   2. 实现 IPackProvider（薄壳，通常只是包构造函数）
//   3. MoeAudio::RegisterPackProvider() 一行注册
//   4. 资源清单写 "pack": "<格式id>"
// 引擎与管理器零改动。
//
// 接口签名纪律：全部使用 C 类型（const char* / void*+size / 错误码），
// 不传 std::string / std::vector / 异常，便于将来按需包一层 C 壳。
// ========================================================================

/**
 * @brief 封包操作结果错误码
 */
enum class MOE_PackResult {
    Ok,                 ///< 成功
    UnsupportedFormat,  ///< 格式不受当前 provider 支持
    InvalidFormat,      ///< 文件头无效 / 版本不兼容
    KeyDerivationFailed,///< 密钥派生失败（口令错误或派生算法失败）
    DecryptFailed,      ///< 解密失败（密钥不匹配或数据损坏）
    IntegrityFailed,    ///< 完整性校验失败
    IoError,            ///< 文件读取失败
    OutOfMemory         ///< 内存分配失败
};

/**
 * @brief 容器内明文字节流的音频编码提示
 * @note 告诉引擎"解出来的明文是什么编码的音频"，
 *       供 miniaudio 解码器初始化时使用；Unknown 表示让解码器自动探测。
 */
enum class MOE_PackEncoding {
    Unknown,  ///< 未知，解码器自动探测
    Wav,      ///< RIFF WAVE
    Flac,     ///< FLAC 无损
    Mp3,      ///< MPEG Audio Layer III
    Vorbis    ///< Ogg Vorbis
};

/**
 * @brief 打开容器后的流元信息
 */
struct MOE_PackMetadata {
    uint64_t plaintext_size = 0;   ///< 明文字节流总长度（解密解压后、音频解码前；
                                    ///< 既不是加密容器在磁盘上的大小，也不是 PCM 帧数）
    MOE_PackEncoding encoding = MOE_PackEncoding::Unknown; ///< 明文字节流的音频编码
};

// ========================================================================
// IPackStreamReader — 明文字节流读取器（格式实现继承本类）
// ========================================================================
class IPackStreamReader {
public:
    virtual ~IPackStreamReader() = default;

    /**
     * @brief 打开容器文件并初始化解密状态
     *
     * 【调用线程：命令线程】允许文件 IO、密钥派生、加锁等阻塞操作。
     * credential 为应用层口令，语义由 provider 定义（同一格式内自洽）；
     * 未加密容器可传空字符串。
     *
     * @param path 容器文件路径（真实文件系统绝对路径）
     * @param credential 口令字符串，可为 nullptr 或 ""
     * @return 成功返回 MOE_PackResult::Ok；成功后 metadata() 才有效
     */
    virtual MOE_PackResult open(const char* path, const char* credential) = 0;

    /**
     * @brief 顺序读取明文字节，可跨解密块边界
     *
     * 【⚠️ 调用线程：SDL 音频回调线程（实时）】
     * 本方法在实时音频回调内被调用。若实现在此路径中 malloc / 加锁 / 执行
     * 阻塞式系统调用：音频回调将超时 → 输出欠载爆音 → AAudio 流断连
     * （设备 reset）；OpenSL ES 后端上超时会直接丢失音频设备。
     * 这不是风格建议，是硬约束。
     *
     * @param buffer 输出缓冲区（调用方分配）
     * @param size 期望读取的字节数
     * @return 实际读取的字节数；0 表示 EOF 或错误（用 last_error 区分）
     */
    virtual size_t read_bytes(void* buffer, size_t size) = 0;

    /**
     * @brief 在明文字节流内定位
     *
     * 【⚠️ 调用线程：SDL 音频回调线程（实时）】约束同 read_bytes。
     * @param offset 偏移量
     * @param origin 基准位置：0=流首(SET) 1=当前位置(CUR) 2=流尾(END)
     * @return 定位成功返回 true
     */
    virtual bool seek_bytes(int64_t offset, int origin) = 0;

    /**
     * @brief 当前在明文字节流中的位置
     */
    virtual uint64_t tell_bytes() const = 0;

    /**
     * @brief 明文字节流是否已读到末尾
     */
    virtual bool is_eof() const = 0;

    /**
     * @brief 重置读取位置到明文字节流开头（循环播放场景使用）
     * @return 重置成功返回 true
     */
    virtual bool reset() = 0;

    /**
     * @brief 关闭文件并清零解密状态与所有敏感数据
     *
     * 【调用线程：命令线程】
     * @note 接口不变量：close() 与析构不得依赖创建它的 IPackProvider
     *       仍然存活（不得回指 provider）。
     */
    virtual void close() = 0;

    /**
     * @brief 最近一次操作的错误码
     */
    virtual MOE_PackResult last_error() const = 0;

    /**
     * @brief 容器元信息（仅 open 成功后有效）
     */
    virtual MOE_PackMetadata metadata() const = 0;
};

// ========================================================================
// IPackProvider — 封包格式提供者（格式实现继承本类）
// ========================================================================
class IPackProvider {
public:
    virtual ~IPackProvider() = default;

    /**
     * @brief 格式标识符
     * @return 用于注册与资源清单引用的字符串，如 "moe" / "pak" / "xp3"
     * @note 返回的指针生命周期须覆盖 provider 对象生命周期
     */
    virtual const char* format_id() const = 0;

    /**
     * @brief 创建一个字节流读取器实例
     * @return 新的读取器对象（未打开状态），随后由引擎调 open()
     */
    virtual std::unique_ptr<IPackStreamReader> create_reader() = 0;

    /**
     * @brief 全量解包到内存（服务①）
     *
     * 【调用线程：命令线程】允许阻塞。
     * 返回的缓冲区必须通过 free_buffer() 释放——谁分配谁释放，
     * 保证内存不跨分配器边界。
     *
     * @param path 容器文件路径
     * @param credential 口令字符串，可为 nullptr 或 ""
     * @param out_data [输出] 解出的明文数据缓冲区
     * @param out_size [输出] 明文数据字节数
     * @return 成功返回 MOE_PackResult::Ok
     */
    virtual MOE_PackResult unpack_to_memory(const char* path, const char* credential,
                                            void** out_data, size_t* out_size) = 0;

    /**
     * @brief 释放 unpack_to_memory 返回的缓冲区
     * @param data unpack_to_memory 输出的指针，可为 nullptr
     */
    virtual void free_buffer(void* data) = 0;
};

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

// moe 封包格式适配器 — 全库唯一允许引用 MoePack 头文件与 libsodium 的编译单元
//
// 将 MoePack 的解包能力（MoeUnpack / MoeSharedStreamReader）适配到引擎的
// IPackProvider / IPackStreamReader 抽象接口。类定义全部收在本文件内，
// 对外只暴露 include/pack/moepack/moe_pack_factory.h 中的工厂函数。
//
// 密钥缓存：Argon2id 密钥派生开销大（单次数十至数百毫秒），内部以
// (口令, salt) 为键缓存派生密钥——共享 salt 的封包（固定盐打包模式）
// 全生命周期只派生一次；派生成本与文件数、播放次数无关。
// 缓存随 provider 与 reader 的 shared_ptr 存活，析构时清零全部密钥。

#include "pack/moepack/moe_pack_factory.h"
#include "MoeUnpack.h"
#include "MoeSharedStreamReader.h"
#include "LL_MOE_LOG.h"
#include <array>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <utility>

namespace {

/// moe 派生密钥长度（XChaCha20-Poly1305 密钥，32 字节）
constexpr size_t kMoeDerivedKeyBytes = crypto_secretstream_xchacha20poly1305_KEYBYTES;
/// moe Argon2id 盐值长度（16 字节）
constexpr size_t kMoeSaltBytes = crypto_pwhash_SALTBYTES;

// ─── MoeKeyCache：Argon2id 派生密钥缓存 ─────────────────────────
// 线程安全；仅在 reader open 路径（命令线程）访问，
// read_bytes/seek_bytes 路径不触碰本缓存（实时契约）。

class MoeKeyCache {
public:
    MoeKeyCache() = default;
    ~MoeKeyCache() {
        // 清零全部缓存的派生密钥
        for (auto& pair : keys_) {
            sodium_memzero(pair.second.data(), pair.second.size());
        }
    }

    bool find_key(const std::string& credential,
                  const unsigned char* salt,
                  unsigned char key_out[kMoeDerivedKeyBytes]) {
        std::lock_guard<std::mutex> lock(mtx_);
        CacheKey key;
        key.first = credential;
        std::memcpy(key.second.data(), salt, kMoeSaltBytes);

        auto it = keys_.find(key);
        if (it == keys_.end()) return false;
        std::memcpy(key_out, it->second.data(), kMoeDerivedKeyBytes);
        return true;
    }

    void store_key(const std::string& credential,
                   const unsigned char* salt,
                   const unsigned char* key) {
        std::lock_guard<std::mutex> lock(mtx_);
        CacheKey k;
        k.first = credential;
        std::memcpy(k.second.data(), salt, kMoeSaltBytes);

        CacheVal v;
        std::memcpy(v.data(), key, kMoeDerivedKeyBytes);
        keys_[std::move(k)] = std::move(v);
    }

private:
    using CacheKey = std::pair<std::string, std::array<unsigned char, kMoeSaltBytes>>;
    using CacheVal = std::array<unsigned char, kMoeDerivedKeyBytes>;

    std::mutex mtx_;
    std::map<CacheKey, CacheVal> keys_;
};

// ─── 内部工具 ───────────────────────────────────────────────────

/**
 * 读取文件头中的 Argon2id 盐值。
 * 文件布局: MoeHeader(98) + stream_header(24) + salt(16) + 分块密文，
 * 盐值偏移与 MoeSharedStreamReader::derive_key 的定位方式一致。
 */
bool peek_salt(const char* path, unsigned char salt_out[kMoeSaltBytes]) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;

    file.seekg(static_cast<std::streamoff>(sizeof(MoeHeader))
             + crypto_secretstream_xchacha20poly1305_HEADERBYTES);
    if (!file) return false;

    file.read(reinterpret_cast<char*>(salt_out), kMoeSaltBytes);
    return file && file.gcount() == static_cast<std::streamsize>(kMoeSaltBytes);
}

MOE_PackResult map_error(MoeSharedStreamReader::Error e) {
    switch (e) {
    case MoeSharedStreamReader::Error::FileOpenFailed:
    case MoeSharedStreamReader::Error::FileReadError:
        return MOE_PackResult::IoError;
    case MoeSharedStreamReader::Error::InvalidMagic:
    case MoeSharedStreamReader::Error::UnsupportedVersion:
    case MoeSharedStreamReader::Error::HeaderParseFailed:
        return MOE_PackResult::InvalidFormat;
    case MoeSharedStreamReader::Error::DecryptInitFailed:
    case MoeSharedStreamReader::Error::DecryptionFailed:
        return MOE_PackResult::DecryptFailed;
    case MoeSharedStreamReader::Error::IntegrityCheckFailed:
        return MOE_PackResult::IntegrityFailed;
    case MoeSharedStreamReader::Error::None:
    default:
        return MOE_PackResult::Ok;
    }
}

MOE_PackEncoding map_encoding(uint32_t moe_fmt) {
    // MoeHeader.audio_format 的取值见 MOE_Pack_AudioFormat
    switch (moe_fmt) {
    case 1: return MOE_PackEncoding::Wav;
    case 2: return MOE_PackEncoding::Flac;
    case 3: return MOE_PackEncoding::Mp3;
    case 4: return MOE_PackEncoding::Vorbis;
    case 0:
    default: return MOE_PackEncoding::Unknown;
    }
}

// ─── MoePackReader：moe 封包字节流读取器 ─────────────────────────
// 内部复用 MoeSharedStreamReader：open 时从密钥缓存取派生密钥
// （未命中则现场派生并回填缓存），后续读取/寻址全部转发。

class MoePackReader : public IPackStreamReader {
public:
    explicit MoePackReader(std::shared_ptr<MoeKeyCache> key_cache)
        : key_cache_(std::move(key_cache)) {
    }

    ~MoePackReader() override {
        close();  // 不依赖 provider 存活（接口不变量）
    }

    MOE_PackResult open(const char* path, const char* credential) override {
        if (!path) return MOE_PackResult::InvalidFormat;

        const std::string cred = credential ? credential : "";

        // 读取盐值 → 查密钥缓存 → 未命中现场派生并回填
        unsigned char salt[kMoeSaltBytes];
        if (!peek_salt(path, salt)) {
            return MOE_PackResult::IoError;
        }

        unsigned char derived[kMoeDerivedKeyBytes];
        if (!key_cache_->find_key(cred, salt, derived)) {
            if (!MoeSharedStreamReader::derive_key(path, cred.c_str(), derived)) {
                sodium_memzero(derived, sizeof(derived));
                return MOE_PackResult::KeyDerivationFailed;
            }
            key_cache_->store_key(cred, salt, derived);
            LL_MOE_CORE_DEBUG("MoePackReader::open: 密钥派生完成并已缓存 {}", path);
        }

        if (!reader_.open(path, derived)) {
            sodium_memzero(derived, sizeof(derived));
            return map_error(reader_.error());
        }
        sodium_memzero(derived, sizeof(derived));

        return MOE_PackResult::Ok;
    }

    size_t read_bytes(void* buffer, size_t size) override {
        return reader_.read_bytes(buffer, size);
    }

    bool seek_bytes(int64_t offset, int origin) override {
        return reader_.seek_bytes(offset, origin);
    }

    uint64_t tell_bytes() const override {
        return reader_.tell_bytes();
    }

    bool is_eof() const override {
        return reader_.is_eof();
    }

    bool reset() override {
        return reader_.reset();
    }

    void close() override {
        reader_.close();
    }

    MOE_PackResult last_error() const override {
        return map_error(reader_.error());
    }

    MOE_PackMetadata metadata() const override {
        const MoeHeader& h = reader_.header();
        MOE_PackMetadata meta;
        meta.plaintext_size = h.original_size;
        meta.encoding = map_encoding(h.audio_format);
        return meta;
    }

private:
    std::shared_ptr<MoeKeyCache> key_cache_;  // 密钥缓存（共享所有权）
    MoeSharedStreamReader reader_;            // moe 流式解密读取器
};

// ─── MoePackProvider：format_id 为 "moe" ────────────────────────

class MoePackProvider : public IPackProvider {
public:
    MoePackProvider() = default;
    ~MoePackProvider() override = default;

    const char* format_id() const override { return "moe"; }

    std::unique_ptr<IPackStreamReader> create_reader() override {
        return std::make_unique<MoePackReader>(key_cache_);
    }

    MOE_PackResult unpack_to_memory(const char* path, const char* credential,
                                    void** out_data, size_t* out_size) override {
        try {
            int size = 0;
            unsigned char* data = MoeUnpack::unpack(
                std::string(path ? path : ""),
                size,
                std::string(credential ? credential : ""));

            if (!data || size <= 0) {
                LL_MOE_CORE_ERROR("MoePackProvider::unpack_to_memory: 解包失败 {}", path);
                return MOE_PackResult::DecryptFailed;
            }

            *out_data = data;
            *out_size = static_cast<size_t>(size);
            return MOE_PackResult::Ok;
        }
        catch (const std::exception& e) {
            LL_MOE_CORE_ERROR("MoePackProvider::unpack_to_memory: 解包失败 {} ({})",
                              path, e.what());
            return MOE_PackResult::DecryptFailed;
        }
        catch (...) {
            LL_MOE_CORE_ERROR("MoePackProvider::unpack_to_memory: 解包失败 {} (未知异常)", path);
            return MOE_PackResult::DecryptFailed;
        }
    }

    void free_buffer(void* data) override {
        // MoeUnpack 内部以 malloc 分配（UniquePtr_uChar 使用 free 删除器）
        free(data);
    }

private:
    std::shared_ptr<MoeKeyCache> key_cache_ = std::make_shared<MoeKeyCache>();
};

} // namespace

std::unique_ptr<IPackProvider> create_moe_pack_provider() {
    return std::make_unique<MoePackProvider>();
}

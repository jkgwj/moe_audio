// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "moe_audio.h"
#include "pack/pack_registry.h"
#include "LL_MOE_LOG.h"

#ifdef MOE_AUDIO_ENABLE_MOEPACK
#include "pack/moepack/moe_pack_factory.h"
#endif

// ======== 静态成员定义 ========
AudioEngine*       MoeAudio::eng   = nullptr;
AudioDataManager*  MoeAudio::mgr   = nullptr;
Timer*             MoeAudio::timer = nullptr;
std::string        MoeAudio::manifest_path_;

// ======== 公开接口实现 ========

bool MoeAudio::RegisterPackProvider(std::unique_ptr<IPackProvider> provider) {
    return PackRegistry::Instance().register_provider(std::move(provider));
}

AudioEngine* MoeAudio::Init(std::string data_path, std::string unpack_key) {
    mgr = AudioDataManager::Instance();
    mgr->set_unpack_key(unpack_key);

#ifdef MOE_AUDIO_ENABLE_MOEPACK
    // 注册内置 moe 适配器；"moe" 已被第三方注册时跳过（第三方优先）
    if (!PackRegistry::Instance().has_format("moe")) {
        PackRegistry::Instance().register_provider(create_moe_pack_provider());
    }
#endif

    // 先开引擎（设备率先就绪），清单/常驻资源加载时才拿得到设备采样率做
    // 源率→设备率重采样（引擎构造不依赖 manager，Start 只起命令线程 + 开设备）
    eng = AudioEngine::Instance();
    eng->set_data_manager(mgr);
    mgr->set_engine(eng);

    if (!eng->Start()) {
        LL_MOE_ERROR("MoeAudio::Init: 引擎启动失败");
        timer = nullptr;
        return nullptr;
    }

    if (mgr->load_audio_manifest(data_path, eng->get_sample_rate())) {
        manifest_path_ = data_path;
    } else {
        LL_MOE_ERROR("MoeAudio::Init: 资源清单加载失败 '{}'", data_path);
    }

    timer = mgr->get_timer();
    // 重新设置淘汰计时器：单例构造只设置一次；Free 后再次 Init 若不重新设置，淘汰计时器将不再触发
    mgr->arm_eviction_timer();
    return eng;
}

bool MoeAudio::ReloadRegistry(const std::string& data_path) {
    if (!eng || !mgr) {
        LL_MOE_ERROR("MoeAudio::ReloadRegistry: 模块未初始化");
        return false;
    }

    const std::string path = data_path.empty() ? manifest_path_ : data_path;
    if (path.empty()) {
        LL_MOE_ERROR("MoeAudio::ReloadRegistry: 未指定且没有可复用的清单路径");
        return false;
    }

    // 先解析校验：坏清单不触碰任何运行状态
    AudioDataManager::PreparedRegistry prepared;
    if (!mgr->PrepareRegistry(path, prepared)) {
        return false;
    }

    // 两段之间保持重载窗口：Play_ex 不会把旧代资源挂回通道
    AudioEngine::ScopedReload reload_scope(*eng);

    if (!eng->Reset()) {
        LL_MOE_ERROR("MoeAudio::ReloadRegistry: 引擎重置失败");
        return false;
    }
    if (!mgr->CommitRegistry(std::move(prepared), eng->get_sample_rate())) {
        LL_MOE_ERROR("MoeAudio::ReloadRegistry: 注册表应用失败");
        return false;
    }

    manifest_path_ = path;
    return true;
}

bool MoeAudio::RestartAndReload(const std::string& data_path) {
    if (!eng || !mgr) {
        LL_MOE_ERROR("MoeAudio::RestartAndReload: 模块未初始化");
        return false;
    }

    const std::string path = data_path.empty() ? manifest_path_ : data_path;
    if (path.empty()) {
        LL_MOE_ERROR("MoeAudio::RestartAndReload: 未指定且没有可复用的清单路径");
        return false;
    }

    // 先解析校验：失败时设备与现有资源都不动
    AudioDataManager::PreparedRegistry prepared;
    if (!mgr->PrepareRegistry(path, prepared)) {
        return false;
    }

    AudioEngine::ScopedReload reload_scope(*eng);

    if (!eng->Restart()) {
        LL_MOE_ERROR("MoeAudio::RestartAndReload: 引擎重启失败");
        // 引擎已完全停止；清空资源（避免旧采样率缓存）后等待宿主重新 Init
        eng->Free();
        mgr->Free();
        timer = nullptr;
        return false;
    }

    if (!mgr->CommitRegistry(std::move(prepared), eng->get_sample_rate())) {
        LL_MOE_ERROR("MoeAudio::RestartAndReload: 注册表应用失败");
        eng->Free();
        mgr->Free();
        timer = nullptr;
        return false;
    }

    manifest_path_ = path;
    return true;
}

const std::string& MoeAudio::LastManifestPath() {
    return manifest_path_;
}

Timer* MoeAudio::GetTimer() {
    return timer;
}

AudioEngine* MoeAudio::GetEngine() {
    return eng;
}

AudioDataManager* MoeAudio::GetManager() {
    return mgr;
}

void MoeAudio::Free() {
    // 固定清理顺序：引擎 → 数据管理器 → 封包注册表。
    // 音频数据对象持有 provider 的 shared_ptr 所有权，
    // registry.clear() 不会使任何存活的音频对象悬空。
    if (eng) {
        eng->Free();
    }
    if (mgr) {
        mgr->Free();
    }
    PackRegistry::Instance().clear();

    // 置空全局指针：单例对象内存常驻，但指针残留非空会误导
    // Free 后的初始化判断（见 moe_audio_c 的 g_initialized 守卫）
    eng = nullptr;
    mgr = nullptr;
    timer = nullptr;
    manifest_path_.clear();
}

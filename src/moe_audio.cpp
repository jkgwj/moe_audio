// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "moe_audio.h"
#include "pack/pack_registry.h"

#ifdef MOE_AUDIO_ENABLE_MOEPACK
#include "pack/moepack/moe_pack_factory.h"
#endif

// ═══════════════════════════════════════════════
// 静态成员定义
// ═══════════════════════════════════════════════
AudioEngine*       MoeAudio::eng   = nullptr;
AudioDataManager*  MoeAudio::mgr   = nullptr;
Timer*             MoeAudio::timer = nullptr;

// ═══════════════════════════════════════════════
// 公开接口实现
// ═══════════════════════════════════════════════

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
    // 源率→设备率重采样（引擎构造不依赖 manager，仅起命令线程 + 开设备）
    eng = AudioEngine::Instance();
    eng->set_data_manager(mgr);
    mgr->set_engine(eng);

    mgr->load_audio_manifest(data_path, eng->get_sample_rate());
    timer = mgr->get_timer();
    // 重武装淘汰计时器：单例构造只武装一次，Free→再 Init 后不重设会永久哑火
    mgr->arm_eviction_timer();
    return eng;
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
}

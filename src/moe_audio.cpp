#include "moe_audio.h"

// ═══════════════════════════════════════════════
// 静态成员定义
// ═══════════════════════════════════════════════
AudioEngine*       MoeAudio::eng   = nullptr;
AudioDataManager*  MoeAudio::mgr   = nullptr;
Timer*             MoeAudio::timer = nullptr;

// ═══════════════════════════════════════════════
// 公开接口实现
// ═══════════════════════════════════════════════

AudioEngine* MoeAudio::Init(std::string data_path, std::string unpack_key) {
    mgr = AudioDataManager::Instance();
    mgr->set_unpack_key(unpack_key);
    mgr->load_audio_manifest(data_path);
    timer = mgr->get_timer();

    eng = AudioEngine::Instance();
    eng->set_data_manager(mgr);
    mgr->set_engine(eng);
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
    if (eng) {
        eng->Free();
    }
    if (mgr) {
        mgr->Free();
    }
}

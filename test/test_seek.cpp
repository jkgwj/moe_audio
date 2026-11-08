// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

// test_seek.cpp — 随机跳转播放（seek）测试
//
// 验证 IStreamCursor 游标抽象 + SEEK 命令：
//   ① Playing 通道 seek → 位置前进、继续播放
//   ② Paused 通道 seek → 保持 Paused
//   ③ seek 到末尾 → resume 后自然 Completed
//   ④ 淡出中 seek → 淡出被取消（通道不停）
//   ⑤ Stoped 通道 seek → no-op
//   ⑥ C API：未注册键 → KEY_NOT_FOUND，未播放键 → NOT_PLAYING
//
// key "3" = res/bgm/1.mp3（FileStream，可任意 seek，约 329 秒）。
//
#include "moe_audio.h"
#include "moe_audio_c.h"
#include "LL_MOE_LOG.h"
#include <SDL3/SDL.h>

static int g_failures = 0;

static void check(bool cond, const char* msg) {
    LL_MOE_INFO(cond ? "[PASS] {}" : "[FAIL] {}", msg);
    if (!cond) ++g_failures;
}

int main(void) {
    SetConsoleOutputCP(65001);
    LL_M::LL_MOE_LOG::LL_MOE_Init();
    LL_MOE_INFO("===== seek 随机跳转播放测试 =====");

    if (!SDL_Init(SDL_INIT_AUDIO)) {
        LL_MOE_ERROR("SDL 初始化失败: {}", SDL_GetError());
        return 1;
    }

    // 用 C API 初始化（内部调 MoeAudio::Init 并置位 g_initialized 守卫），
    // 引擎指针经 MoeAudio::GetEngine() 取——这样 C API 的 moe_audio_seek 才不被
    // "未初始化"守卫拦截
    if (moe_audio_init(R"(res\audio_manifest.json)", "bleach") != MOE_AUDIO_OK) {
        LL_MOE_ERROR("引擎初始化失败");
        return 1;
    }
    AudioEngine* eng = MoeAudio::GetEngine();
    if (!eng) {
        LL_MOE_ERROR("引擎指针为空");
        return 1;
    }

    const char* key = "3";  // FileStream（可 seek）

    /* ① Playing 通道 seek：位置前进、继续播放 */
    eng->Play_ex(key, 0, 1);
    SDL_Delay(300);
    check(eng->get_channel_state(0) == MOE_AudioState::Playing, "播放进入 Playing");

    uint64_t pos0 = eng->get_position(key);
    eng->seek(key, 30000);  // 跳到 30 秒
    bool moved = false;
    for (int i = 0; i < 200 && !moved; ++i) {
        SDL_Delay(20);
        moved = (eng->get_position(key) > pos0 + 44100);  // 前进至少 1 秒
    }
    check(moved, "seek 后位置前进（播放继续）");

    /* ①-补：position_ms 语义（seek 后跳变；get_time_ms 仍为累计） */
    {
        int rate = eng->get_sample_rate();
        check(rate > 0, "设备采样率有效");
        uint64_t pframes = eng->get_channel_position(0);
        int64_t pms = eng->get_channel_position_ms(0);
        int64_t pms_key = eng->get_position_ms(key);
        int64_t expect_ms = rate > 0
            ? static_cast<int64_t>(pframes * 1000.0 / rate) : 0;
        /* 两次读取之间音频线程可能推进一个缓冲，允许 ±50ms */
        check(pms - expect_ms <= 50 && expect_ms - pms <= 50,
              "position_ms 与 position 换算一致（±50ms）");
        check(pms_key - pms <= 50 && pms - pms_key <= 50,
              "key/通道 position_ms 一致（±50ms）");
        check(pms >= 29500 && pms <= 32000, "seek 后 position_ms 落在目标附近");
        check(eng->get_channel_time_ms(0) < 10000,
              "get_time_ms 保持累计语义（不随 seek 跳到 30s）");

        int64_t c_ms = -1;
        int32_t c_ch = -1;
        check(moe_audio_get_channel_of(key, &c_ch) == MOE_AUDIO_OK && c_ch == 0,
              "C API get_channel_of 定位通道");
        check(moe_audio_get_position_ms(key, &c_ms) == MOE_AUDIO_OK && c_ms >= 29500,
              "C API get_position_ms 可用");
        check(moe_audio_get_channel_position_ms(c_ch, &c_ms) == MOE_AUDIO_OK && c_ms >= 29500,
              "C API get_channel_position_ms 可用");

        int32_t c_rate = 0;
        check(moe_audio_get_sample_rate(&c_rate) == MOE_AUDIO_OK && c_rate == rate,
              "C API get_sample_rate 与 C++ 一致");
    }

    /* ② Paused 通道 seek：保持 Paused */
    eng->SetChannelPaused(0, true);
    SDL_Delay(100);
    check(eng->get_channel_state(0) == MOE_AudioState::Paused, "暂停进入 Paused");
    eng->seek_channel(0, 60000);
    SDL_Delay(200);
    check(eng->get_channel_state(0) == MOE_AudioState::Paused, "Paused 通道 seek 后保持 Paused");
    {
        int64_t pms = eng->get_channel_position_ms(0);
        check(pms >= 59500 && pms <= 60500, "Paused seek 后 position_ms == 目标");
    }

    /* ③ seek 到末尾 → resume 后自然 Completed */
    eng->seek_channel(0, 999999);  // 超长，clamp 到末尾
    eng->SetChannelPaused(0, false);
    bool completed = false;
    for (int i = 0; i < 200 && !completed; ++i) {
        SDL_Delay(20);
        completed = (eng->get_channel_state(0) == MOE_AudioState::Completed);
    }
    check(completed, "seek 到末尾后 resume → 自然 Completed");
    check(eng->get_channel_position_ms(0) >= eng->get_channel_duration_ms(0) - 100,
          "Completed 后 position_ms == 总时长附近");

    /* ④ 淡出中 seek：淡出被取消（通道不停） */
    eng->Play_ex(key, 0, 1);
    SDL_Delay(300);
    eng->fade_out(key, 1000);  // 1 秒淡出
    SDL_Delay(200);
    eng->seek(key, 30000);     // seek 取消淡出
    SDL_Delay(1500);           // 若淡出未取消，此时已 Stoped
    check(eng->get_channel_state(0) == MOE_AudioState::Playing,
          "淡出中 seek → 淡出被取消、通道继续播放");

    /* ⑤ Stoped 通道 seek：no-op */
    eng->StopChannel(0);
    SDL_Delay(100);
    eng->seek_channel(0, 10000);
    SDL_Delay(100);
    check(eng->get_channel_state(0) == MOE_AudioState::Stoped, "Stoped 通道 seek 为 no-op");
    check(eng->get_channel_position_ms(0) == 0, "Stoped 后 position_ms == 0");

    /* ⑥ C API：未注册键 / 未播放键 */
    check(moe_audio_seek("999", 1000) == MOE_AUDIO_ERR_KEY_NOT_FOUND,
          "未注册键 seek 返回 KEY_NOT_FOUND");
    check(moe_audio_seek(key, 1000) == MOE_AUDIO_ERR_NOT_PLAYING,
          "未播放键 seek 返回 NOT_PLAYING");

    moe_audio_free();
    SDL_Quit();

    LL_MOE_INFO("===== 结果: {} 个失败 =====", g_failures);
    return g_failures == 0 ? 0 : 1;
}

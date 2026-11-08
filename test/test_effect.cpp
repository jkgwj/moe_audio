// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

// test_effect.cpp — MoeAudio 效果器使用示例 (SDL3 回调框架)
//
// 演示核心用法:
//   1. MoeAudio::Init() 初始化引擎
//   2. add_sync_callback() 注册定时回调, 在指定时间点切换音效
//   3. Play_ex() 播放, PauseChannel() 暂停, fade_out() 淡出
//   4. MoeAudio::Free() 释放
//
#include "moe_audio.h"
#include "LL_MOE_LOG.h"
#include <SDL3/SDL_main.h>

struct App {
    SDL_Window*   window = nullptr;
    AudioEngine*  eng    = nullptr;
    int channel = 0;
    std::string key = "2";   // 清单数字键 "key": 2 解析后转换为字符串 "2"
    bool done   = false;
};

SDL_AppResult SDL_AppInit(void** appstate, int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    SetConsoleOutputCP(65001);

    auto* app = new App();
    *appstate = app;

    // —— 1. 初始化日志 ——
    LL_M::LL_MOE_LOG::LL_MOE_Init();
    LL_MOE_INFO("===== MoeAudio 效果器示例 =====");

    // —— 2. 初始化 SDL ——
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        LL_MOE_ERROR("SDL 初始化失败: {}", SDL_GetError());
        return SDL_APP_FAILURE;
    }

    app->window = SDL_CreateWindow("MoeAudio Effect Test", 400, 300, 0);
    if (!app->window) {
        LL_MOE_ERROR("窗口创建失败: {}", SDL_GetError());
        return SDL_APP_FAILURE;
    }

    // —— 3. 初始化引擎 ——
    app->eng = MoeAudio::Init(R"(res\audio_manifest.json)","bleach");
    auto* mgr = MoeAudio::GetManager();
    LL_MOE_INFO("引擎初始化完成");

    // —— 4. 注册定时回调: 每个效果 5s 试听 → 5s 恢复正常 → 下一个效果 ——

    // 1s: 回声
    mgr->add_sync_callback(app->key, 1000, [app]() {
        LL_MOE_INFO("【回声效果】模拟声音在山谷中的反射, 延迟300ms, 衰减40%");
        app->eng->clear_effects(app->key);
        app->eng->add_effect(app->key,
            std::make_unique<EchoEffect>(300.0f, 0.4f));
    });
    mgr->add_sync_callback(app->key, 6000, [app]() {
        LL_MOE_INFO("回声效果结束, 恢复正常");
        app->eng->clear_effects(app->key);
    });

    // 11s: 混响
    mgr->add_sync_callback(app->key, 11000, [app]() {
        LL_MOE_INFO("【混响效果】模拟音乐厅的空间感, 房间大小50%, 湿信号30%");
        app->eng->clear_effects(app->key);
        app->eng->add_effect(app->key,
            std::make_unique<ReverbEffect>(0.5f, 0.5f, 0.3f, 0.7f));
    });
    mgr->add_sync_callback(app->key, 16000, [app]() {
        LL_MOE_INFO("混响效果结束, 恢复正常");
        app->eng->clear_effects(app->key);
    });

    // 21s: 低通滤波
    mgr->add_sync_callback(app->key, 21000, [app]() {
        LL_MOE_INFO("【低通滤波】过滤高频, 只保留2000Hz以下的低频成分, 声音变闷");
        app->eng->clear_effects(app->key);
        app->eng->add_effect(app->key,
            std::make_unique<LowpassEffect>(2000.0f));
    });
    mgr->add_sync_callback(app->key, 26000, [app]() {
        LL_MOE_INFO("低通滤波结束, 恢复正常");
        app->eng->clear_effects(app->key);
    });

    // 31s: 高通滤波
    mgr->add_sync_callback(app->key, 31000, [app]() {
        LL_MOE_INFO("【高通滤波】过滤低频, 只保留800Hz以上的高频成分, 声音变薄");
        app->eng->clear_effects(app->key);
        app->eng->add_effect(app->key,
            std::make_unique<HighpassEffect>(800.0f));
    });
    mgr->add_sync_callback(app->key, 36000, [app]() {
        LL_MOE_INFO("高通滤波结束, 恢复正常");
        app->eng->clear_effects(app->key);
    });

    // 41s: 变调     (该效果有问题,不建议使用)
   /* mgr->add_sync_callback(app->key, 41000, [app]() {
        LL_MOE_INFO("【变调效果】升高1.2个半音, 音调明显变高");
        app->eng->clear_effects(app->key);
        app->eng->add_effect(app->key,
            std::make_unique<PitchEffect>(1.2f));
    });
    mgr->add_sync_callback(app->key, 46000, [app]() {
        LL_MOE_INFO("变调效果结束, 恢复正常");
        app->eng->clear_effects(app->key);
    });*/

    // 51s: 淡入
    mgr->add_sync_callback(app->key, 51000, [app]() {
        LL_MOE_INFO("【淡入效果】音量在500ms内从静音渐入到正常, 模拟自然开始");
        app->eng->clear_effects(app->key);
        app->eng->add_effect(app->key,
            std::make_unique<FadeInEffect>(500, 0.0f, 1.0f));
    });
    mgr->add_sync_callback(app->key, 56000, [app]() {
        LL_MOE_INFO("淡入效果结束, 恢复正常");
        app->eng->clear_effects(app->key);
    });

    // 61s: 淡出 (10秒)
    mgr->add_sync_callback(app->key, 61000, [app]() {
        LL_MOE_INFO("【淡出效果】音量在10秒内渐弱至静音, 随后自动停止播放");
        app->eng->clear_effects(app->key);
        app->eng->fade_out(app->key, 10000);
    });

    // 播放结束 (fade_out 完成后引擎自动停止通道)
    mgr->add_sync_callback(app->key, -1, [app]() {
        LL_MOE_INFO("播放结束, 通道已停止");
        app->done = true;
    });

    // —— 5. 开始播放 (无限循环) ——
    LL_MOE_INFO("开始播放 key={}, loop=∞", app->key);
    LL_MOE_INFO("[空格]暂停  [Q]退出");
    app->eng->Play_ex(app->key, app->channel, -1);

    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void* appstate) {
    auto* app = static_cast<App*>(appstate);
    if (app->done) return SDL_APP_SUCCESS;
    SDL_Delay(100);
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event) {
    auto* app = static_cast<App*>(appstate);

    if (event->type == SDL_EVENT_KEY_DOWN) {
        switch (event->key.key) {
        case SDLK_SPACE:
            app->eng->PauseChannel(app->channel);
            LL_MOE_INFO(app->eng->get_channel_state(app->channel) == MOE_AudioState::Paused
                        ? "⏸ 暂停" : "▶ 恢复");
            break;
        case SDLK_Q:
        case SDLK_ESCAPE:
            app->eng->StopChannel(app->channel);
            return SDL_APP_SUCCESS;
        }
    }
    return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void* appstate, SDL_AppResult result) {
    (void)result;
    auto* app = static_cast<App*>(appstate);

    MoeAudio::Free();

    if (app->window) {
        SDL_DestroyWindow(app->window);
    }
    SDL_Quit();

    LL_MOE_INFO("已释放, 退出");
    delete app;
}

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

// test_reload.cpp — 资源注册表热更新 / 引擎硬重启测试
//
// 覆盖：
//   1. 软更新：停播、清通道/缓存、整体替换注册表，注册表外的键返回 KEY_NOT_FOUND；
//   2. 坏清单：返回失败且不影响现有播放与注册表；
//   3. NULL 路径复用上次成功加载的清单；
//   4. 硬更新：重建音频设备与命令线程，封包 provider 保留；
//   5. 挂起态语义：软更新保留，硬更新复位；
//   6. 热更新窗口内 moe_audio_update 返回 OK（不阻塞、不报错）；
//   7. 命令队列灌满后软更新不挂起；
//   8. 音频线程调用热更新返回 WRONG_THREAD；
//   9. Free 后再次 Init 可完整重启（引擎 Start 重构回归）。
//
// 运行前确认工作目录下存在 res/audio_manifest.json 与 res/bgm/ 资源；
// 测试会在 res/ 下生成临时清单并在结束时删除。

#include "moe_audio_c.h"
#include "LL_MOE_LOG.h"
#include <SDL3/SDL.h>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <string>
#include <thread>

static int g_failures = 0;
static std::atomic<moe_audio_result> g_reload_in_cb{ MOE_AUDIO_OK };
static std::atomic<int> g_sync_cb_count{ 0 };

static const char* kManifestPath = "res/audio_manifest.json";
static const char* kManifestV2 = "res/reload_test_v2.json";
static const char* kManifestBad = "res/reload_test_bad.json";

#define CHECK(cond, msg)                                              \
    do {                                                              \
        if (cond) {                                                   \
            LL_MOE_INFO("[PASS] {}", msg);                            \
        } else {                                                      \
            LL_MOE_INFO("[FAIL] {}  (last_error: {})",                \
                        msg, moe_audio_get_last_error());             \
            ++g_failures;                                             \
        }                                                             \
    } while (0)

// 轮询等待键状态到达期望值（异步命令约 10ms 生效）
static int wait_state(const char* key, MOE_AUDIO_STATE expect, int timeout_ms) {
    int waited = 0;
    while (waited < timeout_ms) {
        if (moe_audio_get_state(key) == expect) return 1;
        SDL_Delay(20);
        waited += 20;
    }
    return moe_audio_get_state(key) == expect;
}

// 【音频线程】同步回调：调用热更新应被线程检查拒绝
static void reload_cb(void* user_data) {
    (void)user_data;
    ++g_sync_cb_count;
    g_reload_in_cb.store(moe_audio_reload_registry(nullptr));
}

static bool write_text_file(const char* path, const char* content) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file.is_open()) return false;
    file << content;
    return file.good();
}

// v2 清单：保留一个封包键（验证 provider 保留）与一个文件流键
static bool write_manifest_v2() {
    return write_text_file(kManifestV2, R"({
  "base_path": "res/bgm/",
  "resources": {
    "lazy": [
      { "key": 2, "file": "2.moe", "type": "PackagedStream", "pack": "moe" },
      { "key": 3, "file": "1.mp3", "type": "FileStream" }
    ]
  }
})");
}

int main(void) {
    SetConsoleOutputCP(65001);
    LL_M::LL_MOE_LOG::LL_MOE_Init();
    LL_MOE_INFO("===== 资源注册表热更新测试 =====");

    if (!SDL_Init(SDL_INIT_AUDIO)) {
        LL_MOE_ERROR("SDL 初始化失败: {}", SDL_GetError());
        return 1;
    }

    CHECK(moe_audio_init(kManifestPath, "bleach") == MOE_AUDIO_OK,
          "初始化原清单");

    int32_t rate_before = 0;
    CHECK(moe_audio_get_sample_rate(&rate_before) == MOE_AUDIO_OK && rate_before > 0,
          "读取设备采样率");

    /* 1. 软更新（复用路径）：设备与采样率不变 */
    CHECK(moe_audio_reload_registry(nullptr) == MOE_AUDIO_OK,
          "软更新复用上次路径成功");
    {
        int32_t rate_after = 0;
        CHECK(moe_audio_get_sample_rate(&rate_after) == MOE_AUDIO_OK &&
              rate_after == rate_before,
              "软更新后设备采样率不变");
    }

    /* 2. 播放中替换注册表：通道被停、旧键被移除 */
    CHECK(moe_audio_play("3", -1) == MOE_AUDIO_OK, "播放 key=3（无限循环）");
    CHECK(wait_state("3", MOE_AUDIO_STATE_PLAYING, 2000), "key=3 进入播放");

    CHECK(write_manifest_v2(), "写入 v2 临时清单");
    CHECK(moe_audio_reload_registry(kManifestV2) == MOE_AUDIO_OK,
          "软更新到 v2 清单成功");
    CHECK(moe_audio_get_state("3") == MOE_AUDIO_STATE_NOT_LOADED,
          "软更新后旧通道已停止");
    CHECK(moe_audio_play("1", 1) == MOE_AUDIO_ERR_KEY_NOT_FOUND,
          "v2 之外的键返回 KEY_NOT_FOUND");

    CHECK(moe_audio_play("3", 1) == MOE_AUDIO_OK, "v2 的文件流键可播放");
    CHECK(wait_state("3", MOE_AUDIO_STATE_PLAYING, 2000), "v2 key=3 进入播放");

    // 封包资源必须真正 open() 后才有总时长：用同步通道播放验证 provider 链路
    {
        int64_t duration = 0;
        CHECK(moe_audio_clear_channel(31) == MOE_AUDIO_OK, "清空验证通道");
        CHECK(moe_audio_play_on_channel("2", 31, 1) == MOE_AUDIO_OK,
              "v2 封包键同步播放");
        CHECK(moe_audio_get_channel_state(31) == MOE_AUDIO_STATE_PLAYING,
              "v2 封包 provider 有效：流已成功打开");
        CHECK(moe_audio_get_channel_duration_ms(31, &duration) == MOE_AUDIO_OK &&
              duration > 0,
              "v2 封包键时长可读");
        CHECK(moe_audio_stop_channel(31) == MOE_AUDIO_OK, "停止验证通道");
    }

    /* 3. 坏清单：不触碰现有播放与注册表 */
    CHECK(write_text_file(kManifestBad, "{ this is not valid json "),
          "写入坏清单");
    CHECK(moe_audio_play("3", -1) == MOE_AUDIO_OK, "坏清单测试前播放 key=3");
    CHECK(wait_state("3", MOE_AUDIO_STATE_PLAYING, 2000), "key=3 进入播放");
    CHECK(moe_audio_reload_registry(kManifestBad) == MOE_AUDIO_ERR_FAILED,
          "坏清单软更新返回失败");
    CHECK(moe_audio_get_state("3") == MOE_AUDIO_STATE_PLAYING,
          "坏清单未影响现有播放");

    /* 坏清单硬更新同样不碰设备与播放（Prepare 失败先于拆除） */
    CHECK(moe_audio_restart_and_reload(kManifestBad) == MOE_AUDIO_ERR_FAILED,
          "坏清单硬更新返回失败");
    CHECK(moe_audio_get_state("3") == MOE_AUDIO_STATE_PLAYING,
          "坏清单硬更新未重建设备/未停播");

    /* 4. NULL 路径复用 v2 */
    CHECK(moe_audio_reload_registry(nullptr) == MOE_AUDIO_OK,
          "NULL 路径复用上次成功的 v2 清单");

    /* 5. 挂起态：软更新保留，硬更新复位 */
    CHECK(moe_audio_suspend_all() == MOE_AUDIO_OK, "挂起引擎");
    CHECK(moe_audio_reload_registry(nullptr) == MOE_AUDIO_OK,
          "挂起状态下软更新成功");
    CHECK(moe_audio_is_suspended() == true, "软更新保留挂起态");
    CHECK(moe_audio_resume_all() == MOE_AUDIO_OK, "恢复引擎");

    /* 6. 硬更新：重建设备与命令线程，provider 保留 */
    CHECK(moe_audio_restart_and_reload(kManifestV2) == MOE_AUDIO_OK,
          "硬更新成功");
    {
        int32_t rate_restarted = 0;
        CHECK(moe_audio_get_sample_rate(&rate_restarted) == MOE_AUDIO_OK &&
              rate_restarted > 0,
              "硬更新后设备可用");
        CHECK(moe_audio_is_suspended() == false, "硬更新复位挂起态");
    }
    {
        int64_t duration = 0;
        CHECK(moe_audio_clear_channel(31) == MOE_AUDIO_OK, "清空验证通道");
        CHECK(moe_audio_play_on_channel("2", 31, 1) == MOE_AUDIO_OK,
              "硬更新后封包键同步播放");
        CHECK(moe_audio_get_channel_state(31) == MOE_AUDIO_STATE_PLAYING,
              "硬更新后封包 provider 仍有效：流已成功打开");
        CHECK(moe_audio_get_channel_duration_ms(31, &duration) == MOE_AUDIO_OK &&
              duration > 0,
              "硬更新后封包键时长可读");
        CHECK(moe_audio_stop_channel(31) == MOE_AUDIO_OK, "停止验证通道");
    }

    /* 7. 热更新窗口内 update 不报错、不阻塞 */
    {
        std::atomic<bool> stop{ false };
        std::atomic<int> bad_updates{ 0 };
        std::thread updater([&stop, &bad_updates]() {
            while (!stop.load()) {
                if (moe_audio_update(1) != MOE_AUDIO_OK) {
                    ++bad_updates;
                }
                SDL_Delay(1);
            }
        });
        CHECK(moe_audio_restart_and_reload(kManifestV2) == MOE_AUDIO_OK,
              "并发 update 下硬更新成功");
        stop.store(true);
        updater.join();
        CHECK(bad_updates.load() == 0, "热更新窗口内 update 均返回 OK");
    }

    /* 8. 命令队列灌满后软更新不挂起（Reset 会丢弃旧命令） */
    for (int i = 0; i < 200; ++i) {
        (void)moe_audio_play("3", 1);
    }
    CHECK(moe_audio_reload_registry(nullptr) == MOE_AUDIO_OK,
          "队列灌满后软更新成功");
    CHECK(moe_audio_get_state("3") == MOE_AUDIO_STATE_NOT_LOADED,
          "队列中的旧命令已被丢弃");

    /* 9. 音频线程调用热更新 → WRONG_THREAD */
    g_reload_in_cb.store(MOE_AUDIO_OK);
    g_sync_cb_count.store(0);
    CHECK(moe_audio_add_sync_callback("3", 200, reload_cb, nullptr) == MOE_AUDIO_OK,
          "注册音频线程回调");
    CHECK(moe_audio_play("3", -1) == MOE_AUDIO_OK, "注册后播放 key=3");
    SDL_Delay(800);
    CHECK(g_sync_cb_count.load() > 0, "音频线程回调已触发");
    CHECK(g_reload_in_cb.load() == MOE_AUDIO_ERR_WRONG_THREAD,
          "音频线程热更新返回 WRONG_THREAD");
    CHECK(moe_audio_clear_sync_callbacks("3") == MOE_AUDIO_OK,
          "清除同步回调");

    /* 10. Free 后再次 Init：完整重启回归 */
    CHECK(moe_audio_free() == MOE_AUDIO_OK, "free 成功");
    CHECK(moe_audio_init(kManifestPath, "bleach") == MOE_AUDIO_OK,
          "free 后再次 init 成功");
    CHECK(moe_audio_play("3", 1) == MOE_AUDIO_OK, "重启后播放 key=3");
    CHECK(wait_state("3", MOE_AUDIO_STATE_PLAYING, 2000), "重启后 key=3 进入播放");
    CHECK(moe_audio_free() == MOE_AUDIO_OK, "收尾 free 成功");

    /* 清理临时清单 */
    std::remove(kManifestV2);
    std::remove(kManifestBad);

    SDL_Quit();
    LL_MOE_INFO("===== 结果: {} 个失败 =====", g_failures);
    return g_failures == 0 ? 0 : 1;
}

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

/*
 * c_api_smoke.cpp — C API 冒烟测试
 *
 * 验证 moe_audio_c.h 的 C API 接口层（经 extern "C" 从 C++ 调用）：
 *   1. 基本播放流程（清单加载、播放、音效、回调、淡出）；
 *   2. 旧清单写法别名键（key=1）实播闭环；
 *   3. pause/resume 幂等语义（双击不反转）；
 *   4. suspend/resume：时间冻结与恢复（含幂等）；
 *   5. 音频线程调用检查（同步回调内调用 suspend_all 返回 WRONG_THREAD）；
 *   6. 资源淘汰实跑（update 快进驱动）；
 *   7. Free 的约定与释放后的守卫。
 *
 * 节奏说明：每个动作后留 3 秒聆听缓冲并打印 [听感] 提示，测试可全程
 * 用耳朵跟听（总时长约 35 秒）。日志直接使用 LL_MOE_LOG（与 test_seek 一致）。
 * 任一断言失败打 [FAIL]，退出码非零。
 */

#include "moe_audio_c.h"
#include "LL_MOE_LOG.h"
#include <SDL3/SDL.h>
#include <string.h>

static int g_failures = 0;
static moe_audio_result g_suspend_in_cb = MOE_AUDIO_OK;
static int g_sync_cb_count = 0;

/* 断言：命中打 [PASS]，未命中打 [FAIL] 并计数 */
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

/* 聆听缓冲：留出时间让人耳验证当前动作的听感效果 */
#define LISTEN(ms, note)                                              \
    do {                                                              \
        LL_MOE_INFO("[听感] {}（{} 秒）", note, (ms) / 1000);          \
        SDL_Delay(ms);                                                \
    } while (0)

/* 同步回调：在【音频线程】触发。按约定只做轻量操作：
 * 1. 计数；2. 调用 suspend_all，验证 WRONG_THREAD 检查（结构性拒绝，不是崩溃）。
 * 注册于播放前（引擎在 Play 时将回调绑定进通道），在已播 1000ms 时触发。 */
static void sync_cb(void* user_data) {
    (void)user_data;
    ++g_sync_cb_count;
    g_suspend_in_cb = moe_audio_suspend_all();
}

/* 轮询等待键状态到达期望值（异步命令 ~10ms 生效），超时返回当前是否匹配 */
static int wait_state(const char* key, MOE_AUDIO_STATE expect, int timeout_ms) {
    int waited = 0;
    while (waited < timeout_ms) {
        if (moe_audio_get_state(key) == expect) return 1;
        SDL_Delay(20);
        waited += 20;
    }
    return moe_audio_get_state(key) == expect;
}

int main(void) {
    SetConsoleOutputCP(65001);
    /* ======== 启动（与 test_effect 对齐：日志 → SDL → 引擎） ======== */
    LL_M::LL_MOE_LOG::LL_MOE_Init();
    LL_MOE_INFO("===== moe_audio_c 冒烟测试 (版本 {}.{}.{}) =====",
                (moe_audio_get_version() >> 16) & 0xFF,
                (moe_audio_get_version() >> 8) & 0xFF,
                moe_audio_get_version() & 0xFF);
    if (!SDL_Init(SDL_INIT_AUDIO)) {
        LL_MOE_INFO("SDL 初始化失败: {}", SDL_GetError());
        return 1;
    }

    /* ======== 1. 初始化与参数校验 ======== */
    CHECK(moe_audio_init(NULL, NULL) == MOE_AUDIO_ERR_INVALID_ARGUMENT,
          "init(NULL) 返回 INVALID_ARGUMENT");
    CHECK(moe_audio_init("res/audio_manifest.json", "bleach") == MOE_AUDIO_OK,
          "init 加载清单成功");
    {
        int32_t hz = 0;
        CHECK(moe_audio_get_sample_rate(&hz) == MOE_AUDIO_OK && hz > 0,
              "get_sample_rate 返回设备采样率");
        CHECK(moe_audio_get_sample_rate(NULL) == MOE_AUDIO_ERR_INVALID_ARGUMENT,
              "get_sample_rate(NULL) 返回 INVALID_ARGUMENT");
    }
    CHECK(moe_audio_init("res/audio_manifest.json", "bleach") == MOE_AUDIO_ERR_FAILED,
          "重复 init 被拒绝");
    CHECK(moe_audio_play("999", 1) == MOE_AUDIO_ERR_KEY_NOT_FOUND,
          "未注册键返回 KEY_NOT_FOUND");

    /* ======== 2. 播放基线：正常音质、无处理 ========
     * 同步回调须先于 play 注册（引擎在 Play 时绑定进通道），
     * 已播放 1000ms 时在音频线程触发，应命中 WRONG_THREAD 检查。 */
    CHECK(moe_audio_add_sync_callback("2", 1000, sync_cb, NULL) == MOE_AUDIO_OK,
          "注册 C 同步回调成功（Play 前绑定）");
    CHECK(moe_audio_play("2", -1) == MOE_AUDIO_OK, "play(\"2\") 提交成功");
    CHECK(wait_state("2", MOE_AUDIO_STATE_PLAYING, 3000), "键 \"2\" 进入播放");
    {
        float default_vol = 1.0f;
        moe_audio_get_volume("2", &default_vol);
        CHECK(default_vol == 0.7f, "轨道默认音量为 0.7");
    }
    LISTEN(3000, "基线独奏——记住这个干声（默认音量 0.7）");

    /* ======== 3. 双通道混音：别名键 "1" 上通道 5 ======== */
    CHECK(moe_audio_play_on_channel("1", 5, -1) == MOE_AUDIO_OK,
          "play_on_channel(\"1\") 旧写法别名键提交成功");
    CHECK(moe_audio_get_channel_state(5) == MOE_AUDIO_STATE_PLAYING,
          "通道 5（别名键 \"1\"）在播——旧清单写法实播闭环");
    LISTEN(3000, "两路叠加——混音并发");

    /* ======== 4. 通道级独立停止 ======== */
    CHECK(moe_audio_stop_channel(5) == MOE_AUDIO_OK, "停止通道 5");
    CHECK(moe_audio_get_channel_state(5) == MOE_AUDIO_STATE_STOPED,
          "通道 5 已停止");
    LISTEN(3000, "叠加的一路消失，只剩基线");

    /* ======== 5. 回声音效 ======== */
    CHECK(moe_audio_fx_add_echo("2", 300.0f, 0.4f) == MOE_AUDIO_OK,
          "fx_add_echo 成功");
    CHECK(moe_audio_fx_add_echo("888", 300.0f, 0.4f) == MOE_AUDIO_ERR_NOT_PLAYING,
          "对未播键加音效返回 NOT_PLAYING");
    LISTEN(3000, "回声效果——300ms 延迟、40% 衰减");

    /* ======== 6. 清除音效 ======== */
    CHECK(moe_audio_fx_clear("2") == MOE_AUDIO_OK, "清除音效成功");
    LISTEN(3000, "回声消失，回到干声");

    /* ======== 6.5 音效并发压测与提交顺序验证 ========
     * 排空-应用模型的并发验证：
     * a) 播放中主线程高频 add/clear 交错：链状态必须不崩溃、播放不中断、
     *    无队列错误（不得对音效列表进行跨线程裸访问）；
     * b) clear 后 <1ms 内紧跟 add（模拟切换场景的时序），两者按提交顺序生效。 */
    {
        int fails_before = g_failures;
        for (int i = 0; i < 100; ++i) {
            if (moe_audio_fx_add_echo("2", 300.0f, 0.4f) != MOE_AUDIO_OK ||
                moe_audio_get_state("2") != MOE_AUDIO_STATE_PLAYING) {
                ++g_failures;
                break;
            }
            SDL_Delay(20);
            moe_audio_fx_clear("2");
            SDL_Delay(20);
        }
        CHECK(g_failures == fails_before,
              "100 次 add/clear 交错压测：全程无失败、播放不中断");

        int fails_total_order = g_failures;
        moe_audio_fx_clear("2");
        if (moe_audio_fx_add_echo("2", 300.0f, 0.4f) != MOE_AUDIO_OK) ++g_failures;
        SDL_Delay(200);
        if (moe_audio_get_state("2") != MOE_AUDIO_STATE_PLAYING) ++g_failures;
        CHECK(g_failures == fails_total_order,
              "总序回归：clear 后 <1ms 紧跟 add（切场景时序），播放正常");
        moe_audio_fx_clear("2");
        LISTEN(3000, "压测与总序段结束——干声 3 秒");
    }

    /* ======== 7. 幂等暂停：连续两次 pause 不得反转 ======== */
    CHECK(moe_audio_pause("2") == MOE_AUDIO_OK, "pause 第一次提交");
    CHECK(moe_audio_pause("2") == MOE_AUDIO_OK, "pause 第二次提交（间隔 < 命令周期）");
    CHECK(wait_state("2", MOE_AUDIO_STATE_PAUSED, 2000),
          "双 pause 后状态为 PAUSED（无意图反转）");
    LISTEN(3000, "完全静音——幂等暂停（注意：双击不会变播放）");
    CHECK(moe_audio_get_state("2") == MOE_AUDIO_STATE_PAUSED,
          "聆听期间保持暂停");

    /* ======== 8. 恢复播放 ======== */
    CHECK(moe_audio_resume("2") == MOE_AUDIO_OK, "resume 提交");
    CHECK(wait_state("2", MOE_AUDIO_STATE_PLAYING, 2000), "resume 后恢复播放");
    LISTEN(3000, "音乐从暂停点继续");

    /* ======== 9. 系统级挂起：设备暂停，状态不迁移 ======== */
    {
        int64_t t0 = 0, t1 = 0;
        int64_t p0 = 0, p1 = 0;
        moe_audio_get_time_ms("2", &t0);
        moe_audio_get_position_ms("2", &p0);
        CHECK(moe_audio_suspend_all() == MOE_AUDIO_OK, "suspend_all 成功");
        CHECK(moe_audio_is_suspended(), "is_suspended == true");
        CHECK(moe_audio_is_playing("2"), "挂起期间 is_playing 仍 true（状态不迁移）");
        LISTEN(3000, "设备级静音——查询仍显示播放中（与业务暂停语义不同）");
        moe_audio_get_time_ms("2", &t1);
        moe_audio_get_position_ms("2", &p1);
        CHECK(t1 - t0 < 200, "挂起期间时间冻结");
        CHECK(p1 - p0 >= 0 && p1 - p0 < 200, "挂起期间 position_ms 冻结");
        CHECK(moe_audio_suspend_all() == MOE_AUDIO_OK, "重复 suspend_all 幂等");
    }

    /* ======== 10. 系统级恢复 ======== */
    {
        int64_t t1 = 0, t2 = 0;
        int64_t p1 = 0, p2 = 0;
        moe_audio_get_time_ms("2", &t1);
        moe_audio_get_position_ms("2", &p1);
        CHECK(moe_audio_resume_all() == MOE_AUDIO_OK, "resume_all 成功");
        CHECK(moe_audio_resume_all() == MOE_AUDIO_OK, "重复 resume_all 幂等");
        CHECK(!moe_audio_is_suspended(), "is_suspended == false");
        LISTEN(3000, "从冻结点无缝继续");
        moe_audio_get_time_ms("2", &t2);
        moe_audio_get_position_ms("2", &p2);
        CHECK(t2 > t1, "resume_all 后时间重新前进");
        CHECK(p2 > p1, "resume_all 后 position_ms 重新前进");
    }

    /* ======== 11. 音量（异步命令轮询生效）与键/通道查询 ======== */
    {
        int32_t ch = -1;
        char keybuf[64] = {0};
        float vol = 0.0f;
        CHECK(moe_audio_set_volume("2", 0.5f) == MOE_AUDIO_OK, "音量提交");
        {
            int waited = 0;
            moe_audio_get_volume("2", &vol);
            while (vol != 0.5f && waited < 2000) {
                SDL_Delay(20);
                waited += 20;
                moe_audio_get_volume("2", &vol);
            }
        }
        CHECK(vol == 0.5f, "音量设置与读取一致（异步命令生效后）");
        LISTEN(3000, "音量减半");

        /* 通道音量跨播放保留：停止后重播，音量应保持 0.5（Play 不重置） */
        CHECK(moe_audio_stop("2") == MOE_AUDIO_OK, "停止（音量保留验证前置）");
        CHECK(wait_state("2", MOE_AUDIO_STATE_STOPED, 2000), "已停止");
        CHECK(moe_audio_play("2", -1) == MOE_AUDIO_OK, "重播（音量保留验证）");
        CHECK(wait_state("2", MOE_AUDIO_STATE_PLAYING, 3000), "重播成功");
        moe_audio_get_volume("2", &vol);
        CHECK(vol == 0.5f, "重播后轨道音量保持 0.5（Play 不重置音量）");

        CHECK(moe_audio_get_channel_of("2", &ch) == MOE_AUDIO_OK && ch != -1,
              "get_channel_of(\"2\") 找到通道");
        CHECK(moe_audio_get_key_of_channel(ch, keybuf, sizeof(keybuf)) == MOE_AUDIO_OK
              && strcmp(keybuf, "2") == 0, "get_key_of_channel 反查键一致");

        int64_t pos_ms = -1;
        int64_t ch_pos_ms = -1;
        CHECK(moe_audio_get_position_ms("2", &pos_ms) == MOE_AUDIO_OK && pos_ms >= 0,
              "get_position_ms 返回 OK");
        CHECK(moe_audio_get_channel_position_ms(ch, &ch_pos_ms) == MOE_AUDIO_OK
              && ch_pos_ms >= 0, "get_channel_position_ms 返回 OK");
        CHECK(pos_ms - ch_pos_ms <= 50 && ch_pos_ms - pos_ms <= 50,
              "key/通道 position_ms 一致（±50ms）");

        CHECK(moe_audio_set_volume("2", 1.0f) == MOE_AUDIO_OK, "音量恢复提交");
        SDL_Delay(100);  /* 等异步命令生效 */
        LISTEN(1000, "音量恢复");
    }

    /* ======== 12. 淡出后自动停止 ======== */
    CHECK(moe_audio_fade_out("2", 2000) == MOE_AUDIO_OK, "fade_out 提交");
    CHECK(wait_state("2", MOE_AUDIO_STATE_STOPED, 8000),
          "淡出完成后通道自动停止");
    LISTEN(1000, "淡出已结束——一片寂静");

    /* ======== 12.5 资源淘汰实跑 ========
     * 链路：update(delta) 累计满 60s → 到期标志 → 命令线程消费执行淘汰。
     * 验证点：播放中的资源不被回收；非活跃资源回收后重播走懒加载复活；
     * 淡出停止的通道保留 audio_key（与 STOP 通道一致），淘汰不触碰通道
     * 字段（协同所有权）——stop 仍可定位。 */
    {
        CHECK(moe_audio_play("2", -1) == MOE_AUDIO_OK, "重播（淘汰验证前置）");
        CHECK(wait_state("2", MOE_AUDIO_STATE_PLAYING, 3000), "进入播放");
        LISTEN(2000, "淘汰前基线——正在播放");

        /* 播放中快进：活跃资源不得被回收 */
        CHECK(moe_audio_update(60000) == MOE_AUDIO_OK, "播放中 update(60000) 返回 OK");
        SDL_Delay(200);  /* 等命令线程 tick 消费到期标志（≤10ms 周期） */
        CHECK(moe_audio_is_playing("2"), "播放中的资源不被淘汰");

        /* 停止后快进：非活跃资源应被回收 */
        CHECK(moe_audio_stop("2") == MOE_AUDIO_OK, "停止（非活跃快进前置）");
        CHECK(wait_state("2", MOE_AUDIO_STATE_STOPED, 2000), "已停止");
        CHECK(moe_audio_update(60000) == MOE_AUDIO_OK, "停止后 update(60000) 返回 OK");
        SDL_Delay(200);  /* 淘汰在命令线程执行 */

        /* 回收后重播：懒加载复活全链路（引擎缓存与 mgr 条目均已被清） */
        CHECK(moe_audio_play("2", -1) == MOE_AUDIO_OK, "淘汰后重播提交成功");
        CHECK(wait_state("2", MOE_AUDIO_STATE_PLAYING, 5000), "淘汰后重播进入播放（懒加载复活）");
        LISTEN(3000, "淘汰后重播——声音正常");

        /* 连续快进幂等 */
        CHECK(moe_audio_update(60000) == MOE_AUDIO_OK &&
              moe_audio_update(60000) == MOE_AUDIO_OK, "连续 update 幂等返回 OK");
        SDL_Delay(200);

        /* 淡出通道 key 保留 + 淘汰不触碰通道字段 */
        CHECK(moe_audio_fade_out("2", 1000) == MOE_AUDIO_OK, "淡出提交（key 保留验证前置）");
        CHECK(wait_state("2", MOE_AUDIO_STATE_STOPED, 5000), "淡出完成自动停止");
        CHECK(moe_audio_update(60000) == MOE_AUDIO_OK, "淡出后 update(60000) 触发淘汰");
        SDL_Delay(200);
        CHECK(moe_audio_stop("2") == MOE_AUDIO_OK,
              "淡出+淘汰后 stop 仍返回 OK（audio_key 保留，通道可定位）");
        CHECK(moe_audio_play("2", -1) == MOE_AUDIO_OK, "末次重播（收尾前置）");
        CHECK(wait_state("2", MOE_AUDIO_STATE_PLAYING, 5000), "末次重播成功");
        LISTEN(1000, "淘汰段结束");
        moe_audio_stop("2");
        SDL_Delay(100);
    }

    /* ======== 13. 回调与音频线程调用检查（回调已在基线阶段触发） ======== */
    CHECK(g_sync_cb_count > 0, "C 同步回调已被触发");
    CHECK(g_suspend_in_cb == MOE_AUDIO_ERR_WRONG_THREAD,
          "音频线程内 suspend_all 返回 WRONG_THREAD（门禁生效）");

    /* ======== 14. 释放与释放后的守卫 ======== */
    CHECK(moe_audio_free() == MOE_AUDIO_OK, "free 成功");
    CHECK(moe_audio_free() == MOE_AUDIO_OK, "重复 free 幂等");
    CHECK(moe_audio_play("2", -1) == MOE_AUDIO_ERR_NOT_INITIALIZED,
          "free 后 play 返回 NOT_INITIALIZED");
    CHECK(moe_audio_is_suspended() == false, "free 后 is_suspended == false");

    SDL_Quit();
    LL_MOE_INFO("===== 结果: {} 个失败 =====", g_failures);
    return g_failures == 0 ? 0 : 1;
}

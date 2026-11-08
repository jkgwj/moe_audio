// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

// test_eviction.cpp — 资源淘汰与写者串行化测试（独立于效果器示例）
//
// 验证本轮"淘汰驱动缺位根治"的产物：
//   ① 快进淘汰实跑（update(60000) 一步到期 → 命令线程消费 → 非活跃条目回收）
//   ② 计时器 disarm/复活机制（Free 哑火 → arm_eviction_timer 重武装恢复）
//   ③ 淘汰后冷键查询走懒加载（缓存条目 +1，无崩溃）
//   ④ 多线程重叠通道并发 hammer（setup_mutex 写者串行化 + 协同所有权，
//      旧实现为 string/unique_ptr 并发写，堆破坏级竞争）
//   ⑤ 收尾引擎存活回归（hammer 后仍可正常播放）
//
// 快进原理：Timer 为纯 delta 累加，update(60000) 一步到期，无需真实等待 60s。
// 语义说明：淘汰为"每 60s 检查一次、清理当下非活跃（非 Playing/Paused）"——
// 这是既有设计，本轮只做线程安全与所有权，不改变此语义。
// 注：本清单无 pinned 条目（全部 lazy），pinned 常驻路径未被本套件覆盖。
// 引擎 Free→Init 完整重启（设备/命令线程）为既有限制，② 只验证武装机制。
//
#include "moe_audio.h"
#include "resource/audio_data_manager.h"
#include "LL_MOE_LOG.h"
#include <SDL3/SDL.h>
#include <atomic>
#include <thread>
#include <vector>

static int g_failures = 0;

static void check(bool cond, const char* msg) {
    LL_MOE_INFO(cond ? "[PASS] {}" : "[FAIL] {}", msg);
    if (!cond) ++g_failures;
}

int main(void) {
    SetConsoleOutputCP(65001);
    LL_M::LL_MOE_LOG::LL_MOE_Init();
    LL_MOE_INFO("===== 资源淘汰与写者串行化测试 =====");

    if (!SDL_Init(SDL_INIT_AUDIO)) {
        LL_MOE_ERROR("SDL 初始化失败: {}", SDL_GetError());
        return 1;
    }

    AudioEngine* eng = MoeAudio::Init(R"(res\audio_manifest.json)", "bleach");
    AudioDataManager* mgr = MoeAudio::GetManager();
    if (!eng || !mgr) {
        LL_MOE_ERROR("引擎初始化失败");
        return 1;
    }

    /* ① 快进淘汰：非活跃懒加载条目被命令线程回收 */
    eng->Play_ex("2", 0, 1);
    SDL_Delay(300);
    eng->StopChannel(0);
    SDL_Delay(100);
    size_t loaded = mgr->get_cache_count();
    LL_MOE_INFO("[淘汰] 快进前缓存条目数 = {}", loaded);
    mgr->update(60000);   // 本套件固定由本线程（主线程）驱动 Timer
    size_t after = loaded;
    for (int waited = 0; waited < 1000 && after == loaded; waited += 20) {
        SDL_Delay(20);   // 命令线程 tick 消费到期标志（≤10ms 周期）
        after = mgr->get_cache_count();
    }
    LL_MOE_INFO("[淘汰] 快进后缓存条目数 = {}", after);
    check(after < loaded, "非活跃懒加载条目被淘汰回收");

    /* ③ 冷键查询回归：淘汰后查询触发懒加载（缓存条目 +1）。
     * 观测缓存条目而非 duration——流式资源的时长仅在 open 后可知，
     * 纯查询不 open，duration 返回 0 属既有语义（非本轮范围）。 */
    size_t before3 = mgr->get_cache_count();
    int d3 = eng->get_duration_ms("3");
    size_t after3 = mgr->get_cache_count();
    LL_MOE_INFO("[淘汰] 冷键 \"3\" 查询触发懒加载，缓存 {} → {}（流式未 open，duration={}）",
                before3, after3, d3);
    check(after3 > before3, "淘汰后冷键查询触发懒加载（缓存条目增加）");

    /* ② 计时器 disarm/复活机制：
     * Timer::Free 置空回调（旧缺陷：再无任何路径重新武装 → 永久哑火）；
     * arm_eviction_timer 为 MoeAudio::Init 的武装入口，重新武装后淘汰恢复。 */
    mgr->get_timer()->Free();   // 复现 mgr->Free 对计时器的解除武装
    mgr->update(60000);
    size_t before2 = mgr->get_cache_count();
    SDL_Delay(200);
    check(mgr->get_cache_count() == before2, "解除武装后快进不触发淘汰（哑火复现）");
    mgr->arm_eviction_timer();  // 与 MoeAudio::Init 相同的武装入口
    mgr->update(60000);
    size_t after2 = before2;
    for (int waited = 0; waited < 1000 && after2 == before2; waited += 20) {
        SDL_Delay(20);
        after2 = mgr->get_cache_count();
    }
    check(after2 < before2, "重新武装后淘汰恢复（计时器复活机制）");

    /* ④ 并发 hammer：多线程对重叠通道轮番 play/stop/clear/查询，
     * 主线程并发淘汰快进——验证 setup_mutex 写者串行化与协同所有权。 */
    {
        std::atomic<int> ops{0};
        std::vector<std::thread> threads;
        const char* keys[] = { "3", "2", "1" };
        auto hammer = [&](int id) {
            for (int i = 0; i < 40; ++i) {
                AudioEngine* e = MoeAudio::GetEngine();
                int ch = (id + i) % 8;   // 重叠通道：写者互斥必然命中
                switch (i % 4) {
                case 0: e->Play_ex(keys[i % 3], ch, 1); break;
                case 1: e->StopChannel(ch); break;
                case 2: (void)e->get_state(keys[(i + 1) % 3]); break;
                case 3: e->clear_channel(ch); break;
                }
                ops.fetch_add(1);
                SDL_Delay(1);
            }
        };
        for (int t = 0; t < 4; ++t) threads.emplace_back(hammer, t);
        for (int k = 0; k < 2; ++k) {   // hammer 进行中并发淘汰
            SDL_Delay(300);
            mgr->update(60000);
        }
        for (auto& t : threads) t.join();
        LL_MOE_INFO("[hammer] 并发操作完成，共 {} 次", ops.load());
    }

    /* ⑤ 收尾：引擎存活回归——正常播放且随后可停 */
    eng->Play_ex("2", 0, -1);
    bool alive = false;
    for (int waited = 0; waited < 2000 && !alive; waited += 20) {
        SDL_Delay(20);
        alive = eng->get_channel_state(0) == MOE_AudioState::Playing;
    }
    check(alive, "hammer 后引擎可正常播放（存活回归）");
    eng->StopChannel(0);

    MoeAudio::Free();
    SDL_Quit();

    LL_MOE_INFO("===== 结果: {} 个失败 =====", g_failures);
    return g_failures == 0 ? 0 : 1;
}

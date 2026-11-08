// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

// test_resample.cpp — 源率 → 设备率重采样测试
//
// 程序内生成一个 48kHz 的 WAV（3 秒 440Hz 正弦），注册两条清单条目：
//   s48 → FileStream（ma_decoder 流式，内部重采样到设备率）
//   p48 → PCM（MOE_Decoder 全量解码，load 时 SDL 一次性重采样到设备率）
// 在 44.1kHz 设备上播放至自然结束，断言 get_time_ms ≈ get_duration_ms。
// 修复前两者相差约 8%（48k 源按 44.1k 节奏读，变速变调），重采样后对齐。

#include "moe_audio.h"
#include "moe_audio_c.h"
#include "LL_MOE_LOG.h"
#include <SDL3/SDL.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

static int g_failures = 0;

static void check(bool cond, const char* msg) {
    LL_MOE_INFO(cond ? "[PASS] {}" : "[FAIL] {}", msg);
    if (!cond) ++g_failures;
}

// 写一个 16-bit 单声道 WAV（RIFF 头 + 正弦采样），返回是否成功
static bool write_wav(const std::string& path, int sample_rate, int seconds,
                      int freq_hz) {
    const int num_channels = 1;
    const int bits = 16;
    const int total_frames = sample_rate * seconds;
    const int data_size = total_frames * num_channels * (bits / 8);

    std::ofstream f(path, std::ios::binary);
    if (!f) return false;

    auto w32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto w16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };

    f.write("RIFF", 4);
    w32(36 + data_size);
    f.write("WAVE", 4);
    f.write("fmt ", 4);
    w32(16);                                       // fmt chunk 大小
    w16(1);                                        // PCM
    w16(static_cast<uint16_t>(num_channels));
    w32(static_cast<uint32_t>(sample_rate));
    w32(static_cast<uint32_t>(sample_rate * num_channels * bits / 8));
    w16(static_cast<uint16_t>(num_channels * bits / 8));
    w16(static_cast<uint16_t>(bits));
    f.write("data", 4);
    w32(static_cast<uint32_t>(data_size));

    const double two_pi = 6.283185307179586;
    for (int i = 0; i < total_frames; ++i) {
        double t = static_cast<double>(i) / sample_rate;
        int16_t s = static_cast<int16_t>(0.3 * 32767 * std::sin(two_pi * freq_hz * t));
        f.write(reinterpret_cast<const char*>(&s), 2);
    }
    return f.good();
}

// 写测试清单：FileStream + PCM（no_pack 原始 WAV）两条 lazy 条目
static bool write_manifest(const std::string& path, const std::string& wav_name) {
    std::ofstream f(path);
    if (!f) return false;
    f << "{\n"
      << "  \"base_path\": \"./\",\n"
      << "  \"resources\": {\n"
      << "    \"lazy\": [\n"
      << "      { \"key\": \"s48\", \"file\": \"" << wav_name << "\", \"type\": \"FileStream\" },\n"
      << "      { \"key\": \"p48\", \"file\": \"" << wav_name << "\", \"type\": \"PCM\", \"no_pack\": true }\n"
      << "    ]\n"
      << "  }\n"
      << "}\n";
    return f.good();
}

int main(void) {
    SetConsoleOutputCP(65001);
    LL_M::LL_MOE_LOG::LL_MOE_Init();
    LL_MOE_INFO("===== 重采样（源率 → 设备率）测试 =====");

    const char* wav = "test48k.wav";
    const char* manifest = "test_resample_manifest.json";

    if (!write_wav(wav, 48000, 3, 440) || !write_manifest(manifest, wav)) {
        LL_MOE_ERROR("生成测试资产失败");
        return 1;
    }

    if (!SDL_Init(SDL_INIT_AUDIO)) {
        LL_MOE_ERROR("SDL 初始化失败: {}", SDL_GetError());
        return 1;
    }

    if (moe_audio_init(manifest, "") != MOE_AUDIO_OK) {
        LL_MOE_ERROR("引擎初始化失败");
        return 1;
    }
    AudioEngine* eng = MoeAudio::GetEngine();
    if (!eng) {
        LL_MOE_ERROR("引擎指针为空");
        return 1;
    }

    LL_MOE_INFO("设备采样率: {} Hz（48k 源将重采样到该率）", eng->get_sample_rate());

    // 播放至自然结束，断言 time_ms ≈ duration_ms（无变速变调）
    auto run_one = [&](const char* key, const char* name) {
        eng->Play_ex(key, 0, 1);
        bool completed = false;
        for (int i = 0; i < 400 && !completed; ++i) {  // 最多 8 秒
            SDL_Delay(20);
            completed = (eng->get_channel_state(0) == MOE_AudioState::Completed);
        }
        int t = eng->get_time_ms(key);
        // 用通道维度时长：get_duration_ms(key) 读 manager 缓存的模板原型，
        // FileStream 模板未 open、返回 0（已知行为）；通道里才是已 open 的游标
        int d = eng->get_channel_duration_ms(0);
        LL_MOE_INFO("{}: completed={} time_ms={} duration_ms={} 差={}",
                    name, completed, t, d, std::abs(t - d));
        check(completed, (std::string(name) + " 播放至自然结束").c_str());
        check(std::abs(t - d) < 150,
              (std::string(name) + " time_ms ≈ duration_ms（无变速）").c_str());
    };

    run_one("s48", "FileStream 48k");
    eng->StopChannel(0);
    SDL_Delay(100);
    run_one("p48", "PCM 48k");

    moe_audio_free();
    SDL_Quit();

    std::remove(wav);
    std::remove(manifest);

    LL_MOE_INFO("===== 结果: {} 个失败 =====", g_failures);
    return g_failures == 0 ? 0 : 1;
}

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

// test_prefetch.cpp — StreamPrefetchEngine 独立单测
//
// 直接构造 FileStream 游标 + StreamPrefetchEngine，不经过 SDL 设备，
// 验证填充线程与 ring 的：连续 drain / seek / loop 回绕 / EOF→finished / stop。
// 注意：drain 非阻塞，填充线程尚未就绪时返回 0，需轮询等待。

#include "data/sources/file_stream_audio.h"
#include "data/stream_audio_data.h"
#include "data/playback/stream_prefetch_engine.h"
#include "LL_MOE_LOG.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

static int g_failures = 0;

static void check(bool cond, const char* msg) {
    LL_MOE_INFO(cond ? "[PASS] {}" : "[FAIL] {}", msg);
    if (!cond) ++g_failures;
}

// 写一个 16-bit 单声道 WAV（正弦），返回是否成功
static bool write_wav(const std::string& path, int sample_rate, int seconds, int freq_hz) {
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
    w32(16);
    w16(1);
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

// 反复 drain 直到返回 n 帧或超时
static uint64_t drain_poll(StreamPrefetchEngine& eng, std::vector<float>& buf,
                           uint64_t want, int max_tries) {
    uint64_t got = 0;
    for (int i = 0; i < max_tries && got == 0; ++i) {
        got = eng.drain(buf.data(), want);
        if (got == 0) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return got;
}

// 慢源：read_frames 每 chunk sleep，模拟解码比实时慢（触发填充线程跟不上 → underrun）
class SlowStreamSource : public StreamAudioData {
public:
    SlowStreamSource(int rate, uint64_t total, int sleep_ms)
        : rate_(rate), total_(total), sleep_ms_(sleep_ms) {}

    bool open(int) override { frame_ = 0; eof_ = false; return true; }
    void close() override { frame_ = 0; eof_ = false; }

    bool is_eof() const override { return eof_; }

    int64_t seek_frame(uint64_t frame) override {
        frame_ = (frame > total_) ? total_ : frame;
        eof_ = false;
        return static_cast<int64_t>(frame_);
    }

    std::unique_ptr<StreamAudioData> clone() const override {
        return std::make_unique<SlowStreamSource>(rate_, total_, sleep_ms_);
    }

    uint64_t read_frames(void* buffer, uint64_t frame_count, uint64_t /*start_frame*/) override {
        uint64_t n = frame_count;
        if (n > total_ - frame_) n = total_ - frame_;
        if (n == 0) { eof_ = true; return 0; }
        std::this_thread::sleep_for(std::chrono::milliseconds(sleep_ms_));  // 模拟慢解码
        std::fill_n(static_cast<float*>(buffer), n, 0.0f);  // 静音即可
        frame_ += n;
        if (frame_ >= total_) eof_ = true;
        return n;
    }

    SDL_AudioSpec get_audio_spec() const override {
        SDL_AudioSpec s{};
        s.freq = rate_; s.channels = 1; s.format = SDL_AUDIO_F32;
        return s;
    }
    uint64_t get_total_frames() const override { return total_; }
    bool is_valid() const override { return true; }
    int get_duration_ms() const override { return static_cast<int>(total_ * 1000 / rate_); }
    void free() override { close(); }

private:
    int rate_;
    uint64_t total_;
    int sleep_ms_;
    uint64_t frame_ = 0;
    bool eof_ = false;
};

int main(void) {
    SetConsoleOutputCP(65001);
    LL_M::LL_MOE_LOG::LL_MOE_Init();
    LL_MOE_INFO("===== StreamPrefetchEngine 单测 =====");

    const char* wav = "test_prefetch.wav";
    const int rate = 44100;
    if (!write_wav(wav, rate, 1, 440)) {
        LL_MOE_ERROR("生成测试资产失败");
        return 1;
    }

    std::vector<float> buf(4096);  // 足够大，mono

    // ======== 测试 1：单轮完整 drain 到 finished ========
    {
        auto fs = std::make_unique<FileStreamAudio>(wav);
        if (!fs->open(rate)) { LL_MOE_ERROR("open 失败"); return 1; }
        uint64_t total = fs->get_total_frames();
        StreamPrefetchEngine eng(std::move(fs), 1);

        uint64_t drained = 0;
        int safety = 0;
        while (true) {
            uint64_t n = eng.drain(buf.data(), 1024);
            drained += n;
            if (n == 0) {
                if (eng.finished()) break;
                if (++safety > 5000) { check(false, "单轮 underrun 死循环"); break; }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
        check(drained == total, "单轮完整 drain == total");
        check(eng.finished(), "单轮 finished");
        check(eng.position() == total, "单轮 position == total");
    }

    // ======== 测试 2：seek 同步置位置，从目标继续 ========
    {
        auto fs = std::make_unique<FileStreamAudio>(wav);
        if (!fs->open(rate)) { LL_MOE_ERROR("open 失败"); return 1; }
        uint64_t total = fs->get_total_frames();
        StreamPrefetchEngine eng(std::move(fs), 1);

        uint64_t mid = total / 2;
        bool ok = eng.seek(mid);
        check(ok, "seek 落地");
        check(eng.position() == mid, "seek 后 position 同步 == mid");

        uint64_t n = drain_poll(eng, buf, 100, 100);
        check(n > 0, "seek 后能继续 drain");
        check(eng.position() == mid + n, "seek 后 position 从 mid 推进");
    }

    // ======== 测试 3：无限循环不 finished，position 回绕 ========
    {
        auto fs = std::make_unique<FileStreamAudio>(wav);
        if (!fs->open(rate)) { LL_MOE_ERROR("open 失败"); return 1; }
        uint64_t total = fs->get_total_frames();
        StreamPrefetchEngine eng(std::move(fs), -1);

        uint64_t target = total * 5 / 2;  // 2.5 轮
        uint64_t drained = 0;
        int safety = 0;
        while (drained < target) {
            uint64_t n = eng.drain(buf.data(), 1024);
            if (n == 0) {
                if (++safety > 5000) { check(false, "loop underrun 死循环"); break; }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
            drained += n;
        }
        check(!eng.finished(), "无限循环不 finished");
        check(eng.position() == drained % total, "无限循环 position 回绕 == drained%total");
    }

    // ======== 测试 4：慢源触发欠载（填充跟不上时 drain 返回 0，由调用方补静音） ========
    {
        const uint64_t slow_total = 8820;  // 0.2s，10 个 chunk
        auto slow = std::make_unique<SlowStreamSource>(rate, slow_total, 50);  // 每 chunk 50ms ≈ 0.4x 实时
        StreamPrefetchEngine eng(std::move(slow), 1);

        uint64_t drained = 0;
        int safety = 0;
        bool saw_underrun = false;
        while (true) {
            uint64_t n = eng.drain(buf.data(), 1024);
            drained += n;
            if (n == 0) {
                if (eng.finished()) break;
                saw_underrun = true;
                if (++safety > 5000) { check(false, "慢源 drain 死循环"); break; }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
        check(saw_underrun, "慢源触发 underrun（填充跟不上）");
        check(eng.underrun_count() > 0, "underrun 计数 > 0");
        check(drained == slow_total, "慢源最终完整 drain == total");
    }

    std::remove(wav);
    LL_MOE_INFO("===== 结果: {} 个失败 =====", g_failures);
    return g_failures == 0 ? 0 : 1;
}

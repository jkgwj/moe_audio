// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "data/sources/generated_audio.h"
#include <cmath>
#include <cstring>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

GeneratedAudio::GeneratedAudio() = default;

GeneratedAudio::~GeneratedAudio() {
    free();
}

std::unique_ptr<StreamAudioData> GeneratedAudio::clone() const {
    auto copy = std::make_unique<GeneratedAudio>();
    copy->setup(audio_spec_, generator_, total_frames_);
    return copy;
}

bool GeneratedAudio::setup(const SDL_AudioSpec& spec, GeneratorFunc generator,
                           uint64_t total_frames) {
    if (!generator || spec.format != SDL_AUDIO_F32) return false;

    audio_spec_ = spec;
    generator_ = std::move(generator);
    total_frames_ = total_frames;
    is_valid_ = true;
    return true;
}

bool GeneratedAudio::open(int target_rate) {
    (void)target_rate;  // 程序化生成按 setup 时的原生率，不重采样
    started_ = false;
    current_frame_ = 0;
    return true;
}

void GeneratedAudio::close() {
    started_ = false;
}

bool GeneratedAudio::is_eof() const {
    if (total_frames_ == 0) return false; // 无限生成
    return current_frame_ >= total_frames_;
}

int64_t GeneratedAudio::seek_frame(uint64_t frame) {
    current_frame_ = frame;
    started_ = true;
    return frame;
}

SDL_AudioSpec GeneratedAudio::get_audio_spec() const {
    return audio_spec_;
}

uint64_t GeneratedAudio::get_total_frames() const {
    return total_frames_;
}

uint64_t GeneratedAudio::read_frames(void* buffer, uint64_t frame_count,
                                      uint64_t /*start_frame*/) {
    if (!is_valid_ || !buffer || frame_count == 0) return 0;
    if (total_frames_ > 0 && current_frame_ >= total_frames_) return 0;

    uint64_t frames_to_gen = frame_count;
    if (total_frames_ > 0) {
        uint64_t remaining = total_frames_ - current_frame_;
        if (frames_to_gen > remaining) frames_to_gen = remaining;
    }

    auto* float_buf = static_cast<float*>(buffer);
    generator_(float_buf, static_cast<int>(frames_to_gen),
               audio_spec_.channels, audio_spec_.freq);

    current_frame_ += frames_to_gen;
    started_ = true;
    return frames_to_gen;
}

bool GeneratedAudio::is_valid() const {
    return is_valid_ && generator_ != nullptr;
}

int GeneratedAudio::get_duration_ms() const {
    if (total_frames_ == 0) return 0; // 无限
    return frames_to_ms(total_frames_);
}

void GeneratedAudio::free() {
    generator_ = nullptr;
    is_valid_ = false;
}

// 预设生成器

GeneratedAudio::GeneratorFunc GeneratedAudio::sine_wave(float frequency,
                                                         float amplitude) {
    return [frequency, amplitude, phase = 0.0f](float* buffer, int frames,
                                                 int channels, int sample_rate) mutable {
        for (int i = 0; i < frames; ++i) {
            float sample = amplitude * std::sin(2.0f * static_cast<float>(M_PI) *
                                                frequency * phase / sample_rate);
            for (int ch = 0; ch < channels; ++ch) {
                buffer[i * channels + ch] = sample;
            }
            phase += 1.0f;
        }
    };
}

GeneratedAudio::GeneratorFunc GeneratedAudio::square_wave(float frequency,
                                                           float amplitude) {
    return [frequency, amplitude, phase = 0.0f](float* buffer, int frames,
                                                 int channels, int sample_rate) mutable {
        float period = sample_rate / frequency;
        for (int i = 0; i < frames; ++i) {
            float sample = (std::fmod(phase, period) < period * 0.5f)
                ? amplitude : -amplitude;
            for (int ch = 0; ch < channels; ++ch) {
                buffer[i * channels + ch] = sample;
            }
            phase += 1.0f;
        }
    };
}

GeneratedAudio::GeneratorFunc GeneratedAudio::white_noise(float amplitude) {
    return [amplitude](float* buffer, int frames, int channels, int) {
        for (int i = 0; i < frames; ++i) {
            float sample = amplitude * ((rand() / static_cast<float>(RAND_MAX)) * 2.0f - 1.0f);
            for (int ch = 0; ch < channels; ++ch) {
                buffer[i * channels + ch] = sample;
            }
        }
    };
}

GeneratedAudio::GeneratorFunc GeneratedAudio::sweep(float freq_start,
                                                     float freq_end,
                                                     int sweep_duration_ms,
                                                     float amplitude) {
    return [freq_start, freq_end, sweep_duration_ms, amplitude,
            phase = 0.0f](float* buffer, int frames, int channels,
                          int sample_rate) mutable {
        float sweep_frames = sample_rate * sweep_duration_ms / 1000.0f;
        for (int i = 0; i < frames; ++i) {
            float t = (sweep_frames > 0) ? std::fmin(phase / sweep_frames, 1.0f) : 1.0f;
            float freq = freq_start + (freq_end - freq_start) * t;
            float sample = amplitude * std::sin(2.0f * static_cast<float>(M_PI) *
                                                freq * phase / sample_rate);
            for (int ch = 0; ch < channels; ++ch) {
                buffer[i * channels + ch] = sample;
            }
            phase += 1.0f;
        }
    };
}

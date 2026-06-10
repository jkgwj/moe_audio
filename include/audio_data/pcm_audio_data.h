#pragma once
#include "audio_base.h"
#include <vector>
#include <memory>
#include <string>

// 内存中的 PCM 音频数据
// 完整加载到内存，支持多 channel 共享读取 (通过 start_frame 参数)
class PCMAudioData : public AudioBase {
public:
    PCMAudioData() = default;

    // 从内存数据构造
    // data: PCM 原始数据指针
    // data_size: 数据大小 (字节)
    // spec: 音频格式规格
    PCMAudioData(const void* data, uint64_t data_size, const SDL_AudioSpec& spec);



    // 从现有数据创建 (不复制数据，接管所有权)
    static std::unique_ptr<PCMAudioData> create_from_existing(
        void* data, uint64_t data_size, const SDL_AudioSpec& spec);

    // AudioBase 接口
    SDL_AudioSpec get_audio_spec() const override;
    uint64_t get_total_frames() const override;
    uint64_t read_frames(void* buffer, uint64_t frame_count,
                         uint64_t start_frame = 0) override;
    bool is_valid() const override;
    int get_duration_ms() const override;
    void free() override;

    // 额外访问
    const std::vector<uint8_t>& get_raw_data() const { return audio_data_; }
    size_t get_data_size() const { return audio_data_.size(); }

private:
    std::vector<uint8_t> audio_data_;   // PCM 原始数据
    SDL_AudioSpec audio_spec_{};        // 音频格式规格
    uint64_t total_frames_ = 0;         // 总帧数
    bool is_valid_ = false;             // 数据有效性
};

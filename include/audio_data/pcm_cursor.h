#pragma once
#include "audio_data/stream_cursor.h"
#include "audio_data/pcm_audio_data.h"
#include <memory>

// ========================================================================
// PcmCursor — 内存 PCM 的游标
//
// PCM 是共享资产（无内部位置、可随机访问），本类用「shared_ptr<PCMAudioData>
// + 帧索引」把"位置"收进 IStreamCursor 语义：read_next 从 frame_ 读并推进，
// seek 改 frame_。每个通道持有自己的 PcmCursor（帧索引独立），共享同一个
// PCMAudioData 资产。
// ========================================================================
class PcmCursor : public IStreamCursor {
public:
    explicit PcmCursor(std::shared_ptr<PCMAudioData> pcm)
        : pcm_(std::move(pcm)) {}

    uint64_t read_next(void* buffer, uint64_t frame_count) override {
        uint64_t n = pcm_->read_frames(buffer, frame_count, frame_);
        frame_ += n;
        return n;
    }

    bool seek(uint64_t frame) override {
        uint64_t total = pcm_->get_total_frames();
        frame_ = (frame > total) ? total : frame;
        return true;
    }

    uint64_t position() const override {
        return frame_;
    }

    /** 底层共享 PCM 资产（供引擎缓存"是否仍被活跃通道引用"判定用） */
    std::shared_ptr<PCMAudioData> get_pcm() const { return pcm_; }

    SDL_AudioSpec get_audio_spec() const override { return pcm_->get_audio_spec(); }
    uint64_t get_total_frames() const override { return pcm_->get_total_frames(); }
    uint64_t read_frames(void* buffer, uint64_t frame_count, uint64_t start_frame = 0) override {
        return pcm_->read_frames(buffer, frame_count, start_frame);
    }
    bool is_valid() const override { return pcm_->is_valid(); }
    int get_duration_ms() const override { return pcm_->get_duration_ms(); }
    void free() override { pcm_.reset(); }

private:
    std::shared_ptr<PCMAudioData> pcm_;  // 共享 PCM 资产
    uint64_t frame_ = 0;                 // 本游标的帧索引（per-channel 位置）
};

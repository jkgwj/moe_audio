#pragma once
#include "audio_base.h"
#include <atomic>
#include <memory>

// 流式音频数据抽象基类
// 数据不从内存一次性读取，而是从外部源 (磁盘/网络/生成器) 逐块获取
// 每次 Play 创建新实例 (每个实例有独立的读写位置)
// read_frames() 忽略 start_frame 参数，从内部当前位置顺序读取
class StreamAudioData : public AudioBase {
public:
    ~StreamAudioData() override = default;

    // 打开数据源
    virtual bool open() = 0;

    // 关闭数据源
    virtual void close() = 0;

    // 是否已到达数据末尾
    virtual bool is_eof() const = 0;

    // 跳转到指定帧 (返回实际跳转到的帧号，失败返回 -1)
    virtual int64_t seek_frame(uint64_t frame) = 0;

    // read_frames: 从内部当前位置顺序读取，忽略 start_frame
    // 流式实现中 start_frame 参数无意义 (数据是顺序流)
    uint64_t read_frames(void* buffer, uint64_t frame_count,
                         uint64_t start_frame = 0) override = 0;

    // 获取当前读取位置 (帧)
    uint64_t get_current_frame() const { return current_frame_.load(); }

    // 重置到音频起始位置，loop 绕回时由引擎调用
    void restart() override { seek_frame(0); }

    // 克隆: 每次 Play 需要独立实例 (独立读写位置)
    virtual std::unique_ptr<StreamAudioData> clone() const = 0;

protected:
    std::atomic<uint64_t> current_frame_{ 0 };
};

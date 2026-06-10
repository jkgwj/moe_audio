#pragma once
#include "audio_types.h"
#include "audio_config.h"
#include "audio_channel.h"
#include "audio_base.h"
#include "audio_effect.h"
#include "effect_chain.h"
#include <SDL3/SDL_audio.h>
#include <array>
#include <vector>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <unordered_map>
#include <functional>
#include <memory>

// 前向声明
class AudioDataManager;

// 音频引擎: SDL3 多流模型，32 通道独立 SDL_AudioStream
// 上层只需通过 audio_api.h 使用 AudioPlayer 接口
class AudioEngine {
public:
    // 单例
    static AudioEngine* Instance();

    // 依赖注入: 设置数据管理器
    void set_data_manager(AudioDataManager* manager);
    // 由 DataManager 在回收资源前调用，清除引擎侧的残留指针
    void on_resource_evicting(AudioKey key);

    // 播放控制 (AudioKey 为 int 或 string，由 USE_STRING_AUDIO_KEY 控制)
    void Play(AudioKey key, int channel);
    void Play(AudioKey key);
    void Play_ex(AudioKey key, int channel, int loop_count);
    void Play_ex(AudioKey key, int loop_count);
    void Stop(AudioKey key);
    void StopChannel(int channel);
    void Paused(AudioKey key);
    void PauseChannel(int channel);
    void clear_channel(int id);
    MOE_AudioState get_state(AudioKey key);
    MOE_AudioState get_channel_state(int channel);
    void set_volume(AudioKey key, float dst);
    void set_channel_volume(int channel, float dst);
    float get_volume(AudioKey key);
    float get_channel_volume(int channel);
    void set_loop_count(AudioKey key, int loop_count);
    int get_loop_count(AudioKey key);
    int get_channel_loop_count(int channel);
    AudioBase* get_data(AudioKey key);
    int get_channel(AudioKey key);
    AudioKey get_key(int channel);
    uint64_t get_position(AudioKey key);
    uint64_t get_channel_position(int channel);
    int get_time_ms(AudioKey key);
    int get_channel_time_ms(int channel);
    int get_duration_ms(AudioKey key);
    int get_channel_duration_ms(int channel);
    bool is_playing(AudioKey key);
    bool is_channel_playing(int channel);
    void Free();

    // 音效: per-channel 效果链
    // 按 key 添加/清理 — key 未在播放时 warn + 丢弃
    void add_effect(AudioKey key, std::unique_ptr<AudioEffect> effect);
    void clear_effects(AudioKey key);
    // 按 channel 添加/清理 — channel 未播放也保留效果，等待下次 Play 生效
    void add_effect_to_channel(int channel, std::unique_ptr<AudioEffect> effect);
    void clear_channel_effects(int channel);
    // 淡出并在完成后自动暂停
    void fade_out(AudioKey key, int duration_ms = 500);
    void fade_out_channel(int channel, int duration_ms = 500);
    // 音效: 全局 post-mix 效果链
    void add_global_effect(std::unique_ptr<AudioEffect> effect);
    void clear_global_effects();

    // PostMix 回调 (SDL 混音后、输出前触发)
    // buffer: F32 交织格式，可原地修改
    using PostMixCallback = std::function<void(float* buffer, int frames,
                                                int channels, int sample_rate)>;
    void set_postmix_callback(PostMixCallback callback);
    void clear_postmix_callback();

    // 字符串命令系统 (AUDIO_DISABLE_COMMAND 定义时编译为空)
    using CommandCallback = std::function<void(int error_code, const std::string& result)>;
#ifdef AUDIO_ENABLE_COMMAND
    void execute_command(const std::string& cmd, CommandCallback on_result = nullptr);
#else
    void execute_command(const std::string&, CommandCallback = nullptr) {}
#endif

private:
    AudioEngine();
    ~AudioEngine();

    // 命令类型
    enum class CommandType { PLAY, STOP, PAUSE, SET_VOLUME, SET_LOOP };
    struct Command {
        CommandType type;
        AudioKey key;
        int channel;
        int loop_count;
        float volume;
    };

    // 命令处理线程
    void command_processor();
    void process_command(const Command& cmd);
    void submit_command(const Command& cmd);

    // SDL 初始化
    bool initialize_audio();

    // 流绑定管理
    void update_stream_bindings();
    void ensure_audio_device_running();
    void stop_audio_device_if_idle();

    // SDL 回调
    static void SDLCALL stream_callback(void* userdata, SDL_AudioStream* stream,
                                         int additional_amount, int total_amount);
    void handle_stream_data(AudioChannel* channel, SDL_AudioStream* stream,
                            int additional_amount);
    static void SDLCALL postmix_callback_wrapper(void* userdata,
                                                   const SDL_AudioSpec* spec,
                                                   float* buffer,
                                                   int buflen);

    // 同步回调
    void check_sync_callbacks(int channel_id, uint64_t current_time_ms);
    void execute_pending_callbacks(int channel_id);

    // 音频数据获取
    AudioBase* get_audio_data(AudioKey key);
    void cleanup_audio_cache();

    int find_free_channel();
    int find_channel_by_key(AudioKey key);

    // 确保缓冲区大小
    void ensure_temp_buffer_size(uint64_t size);

    // 常量
    static constexpr int MAX_CHANNELS = 32;
    static constexpr size_t MAX_COMMAND_QUEUE_SIZE = 100;
    static constexpr int CLEANUP_INTERVAL = 100;

    // 通道
    std::array<AudioChannel, MAX_CHANNELS> channels_;

    // SDL 音频
    SDL_AudioDeviceID audio_device_ = 0;
    SDL_AudioSpec device_spec_{};
    std::array<SDL_AudioStream*, MAX_CHANNELS> streams_{};  // 预创建的 32 个流
    std::vector<SDL_AudioStream*> active_streams_;           // 当前绑定的流列表
    std::mutex binding_mutex_;
    std::atomic<bool> audio_device_playing_{ false };

    // 临时缓冲区 (用于格式转换)
    std::vector<uint8_t> temp_buffer_;

    // 数据管理器 (依赖注入)
    AudioDataManager* data_manager_ = nullptr;

    // 音频数据缓存
    std::unordered_map<AudioKey, AudioBase*> audio_cache_;
    std::mutex cache_mutex_;
    std::atomic<int> operations_count_{ 0 };

    // 命令队列
    std::queue<Command> command_queue_;
    std::mutex command_mutex_;
    std::condition_variable command_cv_;
    std::thread command_thread_;
    std::atomic<bool> is_running_{ false };

    // 全局效果和 PostMix 回调
    EffectChain global_effects_;
    PostMixCallback postmix_callback_;
    std::mutex postmix_mutex_;

    // 每帧时长 (毫秒)
    double time_per_frame_ms_ = 0.0;

    static AudioEngine* instance;
};

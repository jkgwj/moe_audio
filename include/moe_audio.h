#pragma once
#include "audio_api.h"

class MoeAudio
{
public:
    // 初始化: 加载资源清单 → 创建引擎/管理器 → 注入依赖
    // data_path: audio_manifest.json 的绝对路径
    // unpack_key: 解包密钥 (可选)
    // 返回 AudioEngine* 供外部使用
    static AudioEngine* Init(std::string data_path, std::string unpack_key = "");

    // 获取计时器 (用于手动驱动过期策略)
    static Timer* GetTimer();

    // 获取引擎实例
    static AudioEngine* GetEngine();

    // 获取数据管理器实例
    static AudioDataManager* GetManager();

    // 释放全部资源
    static void Free();

private:
    MoeAudio();
    ~MoeAudio();

    static AudioEngine*       eng;
    static AudioDataManager*  mgr;
    static Timer*             timer;
};

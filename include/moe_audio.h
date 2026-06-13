#pragma once
#include "audio_api.h"

// ========================================================================
// MoeAudio — 音频模块全局入口类
//
// 音频模块统一静态入口，封装模块初始化、实例获取、全局资源释放等能力。
// 负责串联音频引擎、数据管理器、计时器三大核心组件，完成依赖注入与
// 资源清单加载，外部业务代码优先通过此类访问音频相关全局实例。
// 本类为纯静态工具类，禁止外部实例化。
// ========================================================================
class MoeAudio
{
public:
    /**
     * @brief 初始化整个音频模块
     * 执行流程：加载音频资源清单 → 创建音频引擎与数据管理器 → 组件依赖注入
     * @param data_path 音频资源清单 audio_manifest.json 绝对路径
     * @param unpack_key 资源解包密钥，可选参数，默认为空
     * @return 音频引擎实例指针，供外部调用接口
     */
    static AudioEngine* Init(std::string data_path, std::string unpack_key = "");

    /**
     * @brief 获取音频模块全局计时器
     * 主要用于外部手动驱动资源过期淘汰等定时逻辑
     * @return 计时器对象指针
     */
    static Timer* GetTimer();

    /**
     * @brief 获取音频引擎全局实例
     * @return 音频引擎单例指针
     */
    static AudioEngine* GetEngine();

    /**
     * @brief 获取音频数据管理器全局实例
     * @return 音频资源管理器单例指针
     */
    static AudioDataManager* GetManager();

    /**
     * @brief 释放音频模块全部资源
     * 依次销毁引擎、管理器、计时器等组件，退出前统一调用
     */
    static void Free();

private:
    /**
     * @brief 私有默认构造，纯静态类禁止外部实例化
     */
    MoeAudio();

    /**
     * @brief 私有析构，禁止外部销毁实例
     */
    ~MoeAudio();

    static AudioEngine* eng;    // 音频引擎全局静态实例
    static AudioDataManager* mgr;    // 音频数据管理器全局静态实例
    static Timer* timer;  // 音频模块全局计时器实例
};
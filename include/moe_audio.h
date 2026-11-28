/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "audio_api.h"
#include "pack/pack_provider.h"

/**
 * @file moe_audio.h
 * @brief 音频模块入口：初始化、资源清单加载、封包格式注册与统一释放。
 */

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
     * 执行流程：注册内置封包适配器 → 加载音频资源清单 →
     *          创建音频引擎与数据管理器 → 组件依赖注入
     * @param data_path 音频资源清单 audio_manifest.json 路径
     * @param unpack_key 资源解包口令，可选参数，默认为空；
     *        语义由对应封包格式的 provider 定义
     * @return 音频引擎实例指针，供外部调用接口
     * @note 调用前须完成日志初始化（LL_MOE_LOG::LL_MOE_Init，进程内一次）
     *       与 SDL_Init(SDL_INIT_AUDIO)。
     */
    static AudioEngine* Init(std::string data_path, std::string unpack_key = "");

    /**
     * @brief 注册封包格式提供者（接入自定义封包/加密格式的入口）
     *
     * 应在 Init 之前调用；也可在运行期注册——晚注册的格式对其后
     * 首次播放的懒加载资源生效，但无法补救 init 阶段已失败的常驻资源。
     * format_id 与已注册格式冲突时拒绝注册。
     * @param provider 封包格式提供者独占指针（所有权移交）
     * @return 注册成功返回 true
     */
    static bool RegisterPackProvider(std::unique_ptr<IPackProvider> provider);

    /**
     * @brief 软热更新：保留音频设备与命令线程，重置全部播放状态后重载注册表
     *
     * 流程：解析校验新清单 → 引擎重置（停播/清缓存/清音效/postmix）→
     *       整体替换注册表并自动重载常驻资源。解析失败不影响现有状态。
     * 同步阻塞；调用期间其他线程不应调用音频接口（生命周期级独占操作）。
     * @param data_path 新的资源清单路径；空串表示复用上次成功加载的路径
     * @return 成功返回 true
     */
    static bool ReloadRegistry(const std::string& data_path = "");

    /**
     * @brief 硬更新：拆除并重建音频设备与命令线程，然后重载注册表
     *
     * 清单先解析校验：解析失败时设备与现有资源不变。执行阶段失败时模块处于
     * 未初始化状态（引擎与资源已拆除、封包 provider 保留），宿主需重新调用
     * Init（解包口令需重新传入）。
     * @param data_path 新的资源清单路径；空串表示复用上次成功加载的路径
     * @return 成功返回 true
     */
    static bool RestartAndReload(const std::string& data_path = "");

    /**
     * @brief 获取上次成功加载的资源清单路径
     * @return 清单路径；尚未成功加载时为空串
     */
    static const std::string& LastManifestPath();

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
     *
     * 固定清理顺序：引擎 → 数据管理器 → 封包注册表。
     * Free 后仅允许调用 Init / Free / RegisterPackProvider，
     * 其余接口调用为未定义行为。再次 Init 时内置封包适配器自动重注册，
     * 第三方 provider 需重新注册。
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
    static std::string manifest_path_;  // 上次成功加载的资源清单路径
};
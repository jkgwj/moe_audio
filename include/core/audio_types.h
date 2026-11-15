/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include <SDL3/SDL.h>
#include <functional>
#include <queue>
#include <string>

// ========================================================================
// 音频基础类型定义
//
// 包含音频资源键类型、播放状态枚举、同步回调结构体、音频附加信息结构体。
// 通过宏 USE_STRING_AUDIO_KEY 可切换资源键为整型或字符串类型，
// 统一定义音频模块通用数据结构，供全音频组件依赖使用。
// ========================================================================

// 音频资源键类型切换宏：0 = 整型键，1 = 字符串键（默认字符串，
// 对 C API / JNI 的 const char* 键友好；清单里写数字键会被转换为字符串，
// 如 "key": 2 等价于 "key": "2"）
#define USE_STRING_AUDIO_KEY 1

#if USE_STRING_AUDIO_KEY
/** 音频资源唯一标识，当前配置为字符串类型 */
using AudioKey = std::string;
#else
/** 音频资源唯一标识，当前配置为整型 */
using AudioKey = int;
#endif

/**
 * @brief 音频播放状态枚举
 * 标识音频资源/播放通道当前所处工作状态
 */
enum class MOE_AudioState {
    NotLoaded,  ///< 资源未加载：引擎缓存与通道中均无该音频数据
    Playing,    ///< 正常播放中
    Paused,     ///< 已暂停：播放进度保留，可继续播放
    Stoped,     ///< 已停止：播放进度重置至起始位置
    Completed,  ///< 播放完成：音频播放至末尾，进度保留
    Error       ///< 异常状态：加载/解码/播放出现错误
};

// ========================================================================
// _AudioSyncfunc — 音频同步回调结构体
//
// 支持两类回调：定时触发回调、播放结束回调。
// 通过成员 ms 的正负区分类型：大于等于 0 为定时回调，小于 0 为结束回调。
// ========================================================================
struct _AudioSyncfunc {
    int ms = 0;                      ///< 触发时间(毫秒)：>=0 为定时回调，<0 为播放结束回调
    std::function<void()> call_back; ///< 回调执行函数

    /**
     * @brief 默认构造函数
     */
    _AudioSyncfunc() = default;

    /**
     * @brief 带参数构造函数
     * @param _ms 回调触发时间标识
     * @param _cb 回调函数实例
     */
    _AudioSyncfunc(int _ms, std::function<void()> _cb)
        : ms(_ms), call_back(std::move(_cb)) {
    }
};

// ========================================================================
// MOE_AudioInfo — 音频附加信息结构体
//
// 挂载在 AudioBase 上的扩展数据，包含同步回调队列与预留的播放抢占标记。
// 注意：当前引擎未读取 is_cover；指定通道播放始终覆盖该通道原有内容。
// ========================================================================
struct MOE_AudioInfo {
    bool is_cover = false;                       ///< 预留的抢占标记，当前引擎未读取
    std::queue<_AudioSyncfunc> sync_func_queue;  ///< 同步回调任务队列

    /**
     * @brief 向回调队列添加一条同步回调
     * @param ms 回调触发时间标识
     * @param call_back 待执行的回调函数
     */
    void add_sync(int ms, std::function<void()> call_back) {
        sync_func_queue.push({ ms, std::move(call_back) });
    }

    /**
     * @brief 设置预留的抢占标记（当前引擎未读取）
     * @param val 标记值，仅记录，不影响播放行为
     */
    void set_can_cover(bool val) {
        is_cover = val;
    }
};
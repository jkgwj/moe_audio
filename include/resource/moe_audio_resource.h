/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "core/audio_types.h"
#include <string>
#include <vector>
#include <map>

// ========================================================================
// 音频资源定义结构体 & 枚举
//
// 定义音频资源类型、资源管理模式、资源注册条目、清单导出数据结构。
// 主要用于音频资源注册、懒加载逻辑、资源清单文件读写、分类管理等场景，
// 不同资源类型一一对应 AudioBase 派生实现类。
// ========================================================================

/**
 * @brief 音频资源类型枚举
 * 每种类型对应引擎内不同的 AudioBase 派生子类，区分数据来源与加载方式
 */
enum class MOE_AudioType {
    PCM,                  // 内存驻留PCM音频，对应 PCMAudioData
    Generated,            // 程序化生成音频，对应 GeneratedAudio
    FileStream,           // 普通未加密文件流式音频，对应 FileStreamAudio
    PackagedStream,       // 封包流式音频（加密/打包容器），对应 PackagedStreamAudioData；
                          // 实际封包格式由 AudioResourceEntry::pack_format 指定
    NetworkStream         // 网络流式音频，对应 NetworkStreamAudio
};

// ========================================================================
// AudioResourceEntry — 单条音频资源注册信息
//
// 资源注册时填充该结构体数据，音频管理器依靠此信息实现懒加载逻辑。
// 记录资源唯一标识、文件路径、资源类型、封包格式标识等核心信息。
// pack_format 为空表示原始音频文件；非空时必须已在 PackRegistry 注册
// 对应的封包格式（如 "moe"），否则该资源加载失败并报错。
// ========================================================================
struct AudioResourceEntry {
    AudioKey key;               // 音频资源唯一标识
    std::string file_path;      // 音频文件路径
    MOE_AudioType type = MOE_AudioType::PCM;  // 音频资源类型，默认PCM类型
    std::string pack_format;    // 封包格式标识（PackRegistry 的 format_id），空=原始文件
};

/**
 * @brief 音频资源管理模式枚举
 * 对应音频数据管理器的三类资源管控策略
 */
enum _AudioMgrMod
{
    Manual = 0,   // 手动模式：由外部代码手动控制资源加载与释放
    Pinned,       // 常驻模式：对应管理器常驻资源，初始化时统一预加载
    Lazy          // 懒加载模式：对应普通资源，首次播放时才执行加载
};

// ========================================================================
// _AudioResourceData — 按管理模式分组的资源集合
//
// 绑定一种资源管理模式，并维护该模式下所有音频资源注册条目列表，
// 提供快捷接口向列表中新增资源条目。
// ========================================================================
struct _AudioResourceData
{
    _AudioMgrMod mod;                          // 当前分组对应的资源管理模式
    std::vector<AudioResourceEntry> data;       // 该模式下的资源注册信息列表

    /**
     * @brief 向资源列表中添加单条资源注册条目
     * @param entry 待添加的音频资源注册信息
     */
    void add(const AudioResourceEntry& entry)
    {
        data.push_back(entry);
    }
};

// ========================================================================
// AudioResourceOut — 导出外部资源清单结构体
//
// 用于序列化输出音频资源配置至外部文件，记录全局基础路径与全部分类资源。
// 所有音频文件路径均基于基础路径拼接，基础路径为空时自动使用程序运行路径。
// ========================================================================
struct AudioResourceOut
{
    std::string BasePath = "";  // 资源基础路径，子路径均为相对路径；为空则使用 SDL_GetBasePath() 获取程序路径

    std::map<_AudioMgrMod, _AudioResourceData> ResourceMap;  // 按管理模式分类的资源集合映射
};
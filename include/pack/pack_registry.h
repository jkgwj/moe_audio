/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "pack/pack_provider.h"
#include <map>
#include <memory>
#include <mutex>
#include <string>

// ========================================================================
// PackRegistry — 封包格式提供者注册表（模块级单例）
//
// 管理 format_id（如 "moe"）到 IPackProvider 实例的映射。资源清单的
// "pack" 字段引用此处登记的格式；未登记格式对应的资源在加载时报错。
//
// 使用方式：
// - 接入方在 MoeAudio::Init 之前调用 register_provider() 注册自定义格式；
// - 引擎内部按清单的 pack 字段调用 find() 获取提供者。
//
// 线程安全：全部接口持锁，可在任意线程、任意时刻调用。find() 只出现在
// 资源加载路径，不会在【音频线程】调用，因此加锁不影响实时播放。
//
// 所有权：内部持有 shared_ptr，find 返回 shared_ptr 拷贝，音频数据对象
// 持有共享所有权，因此 clear() / 模块释放 / 进程退出均不产生悬空指针。
// register_provider 接收 unique_ptr（所有权移交注册表）；format_id 为空、
// 重复或对象为空时拒绝注册并返回 false。
// ========================================================================
class PackRegistry
{
public:
    /**
     * @brief 获取全局单例实例
     * @return 注册表单例引用
     */
    static PackRegistry& Instance();

    /**
     * @brief 注册封包格式提供者
     * @param provider 提供者对象独占指针（所有权移交注册表）
     * @return 注册成功返回 true；format_id 为空/重复/对象为空返回 false
     */
    bool register_provider(std::unique_ptr<IPackProvider> provider);

    /**
     * @brief 按格式标识查找提供者
     * @param format_id 格式标识字符串（如 "moe"）
     * @return 提供者共享指针（含所有权），未注册返回 nullptr
     */
    std::shared_ptr<IPackProvider> find(const std::string& format_id) const;

    /**
     * @brief 查询格式是否已注册（不取对象）
     * @param format_id 格式标识字符串
     * @return 已注册返回 true
     */
    bool has_format(const std::string& format_id) const;

    /**
     * @brief 清空全部注册（MoeAudio::Free 末尾调用）
     * @note 音频对象持有 shared_ptr 所有权，provider 的真正析构
     *       延迟到最后一个引用释放，不会造成悬空。
     */
    void clear();

    /**
     * @brief 当前已注册格式数量
     * @return 已注册的格式数量
     */
    size_t size() const;

private:
    PackRegistry() = default;
    ~PackRegistry() = default;
    PackRegistry(const PackRegistry&) = delete;
    PackRegistry& operator=(const PackRegistry&) = delete;

    mutable std::mutex mtx_;                                          ///< 全部接口共用的互斥锁
    std::map<std::string, std::shared_ptr<IPackProvider>> providers_; ///< 格式标识 → 提供者
};

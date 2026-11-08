// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 jkgwj

#include "pack/pack_registry.h"
#include "LL_MOE_LOG.h"

PackRegistry& PackRegistry::Instance() {
    static PackRegistry instance;  // C++11 保证线程安全
    return instance;
}

bool PackRegistry::register_provider(std::unique_ptr<IPackProvider> provider) {
    if (!provider || !provider->format_id() || provider->format_id()[0] == '\0') {
        LL_MOE_CORE_ERROR("PackRegistry::register_provider: 无效的 provider 或 format_id");
        return false;
    }

    std::lock_guard<std::mutex> lock(mtx_);
    std::string id = provider->format_id();
    if (providers_.find(id) != providers_.end()) {
        LL_MOE_CORE_WARN("PackRegistry::register_provider: 格式 '{}' 已注册，拒绝重复注册", id);
        return false;
    }

    providers_[id] = std::shared_ptr<IPackProvider>(std::move(provider));
    LL_MOE_CORE_INFO("PackRegistry::register_provider: 格式 '{}' 已注册", id);
    return true;
}

std::shared_ptr<IPackProvider> PackRegistry::find(const std::string& format_id) const {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = providers_.find(format_id);
    return it != providers_.end() ? it->second : nullptr;
}

bool PackRegistry::has_format(const std::string& format_id) const {
    std::lock_guard<std::mutex> lock(mtx_);
    return providers_.find(format_id) != providers_.end();
}

void PackRegistry::clear() {
    std::lock_guard<std::mutex> lock(mtx_);
    providers_.clear();
    LL_MOE_CORE_INFO("PackRegistry::clear: 注册表已清空");
}

size_t PackRegistry::size() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return providers_.size();
}

/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 jkgwj
 */

#pragma once
#include "pack/pack_provider.h"
#include <memory>

// ========================================================================
// 内置 moe 封包适配器工厂
//
// 声明只依赖抽象接口（IPackProvider），不引入任何封包实现或加密库
// 类型；实现位于 MOE_AUDIO_ENABLE_MOEPACK 编译单元内（src/pack/moepack/）。
// 开关关闭时无实现，链接期不引用本函数即不产生依赖。
// ========================================================================

/**
 * @brief 创建内置 moe 封包适配器实例
 * @return format_id 为 "moe" 的封包提供者
 */
std::unique_ptr<IPackProvider> create_moe_pack_provider();

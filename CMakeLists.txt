# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 jkgwj

cmake_minimum_required(VERSION 3.26)
set(PROJECT_NAME "moe_audio")
# 防止安装到系统目录。
set(CMAKE_INSTALL_PREFIX "${CMAKE_BINARY_DIR}" CACHE INTERNAL "")

# 设置项目名称和版本
project(${PROJECT_NAME}
    VERSION 1.0
    LANGUAGES C CXX
)
# 全局语言标准
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin/$<CONFIG>)
# 中间静态库
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin/lib/$<CONFIG>)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin/lib/$<CONFIG>)


# 选项: 内置库 / 上层提供
# 默认全部 ON (向后兼容); 上层已有对应库时设为 OFF 避免重复编译

option(MOE_AUDIO_BUNDLED_SDL3       "Use bundled SDL3"       ON)
option(MOE_AUDIO_BUNDLED_MOEPACK    "Use bundled MoePack"    ON)
option(MOE_AUDIO_BUNDLED_SPDLOG     "Use bundled spdlog"     ON)
option(MOE_AUDIO_BUNDLED_JSON       "Use bundled json"       ON)
option(MOE_AUDIO_BUNDLED_LL_MOE_LOG "Use bundled ll_moe_log" ON)
option(MOE_AUDIO_BUNDLED_TIMER      "Use bundled timer"      ON)
option(MOE_AUDIO_BUILD_TESTS        "Build test executables" ON)

# moe-pack 封包适配器开关：关闭后引擎核心不含任何 moe-pack / libsodium 依赖，
# 清单中对应格式的资源在加载时报"格式未注册"错误（不参与编译，Android 移植用）
option(MOE_AUDIO_ENABLE_MOEPACK     "Enable bundled moe-pack adapter" ON)


add_library(moe_audio_includes INTERFACE)
target_include_directories(moe_audio_includes INTERFACE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/include/ll_moe_log
)

# SDL3
if(MOE_AUDIO_BUNDLED_SDL3)
    add_subdirectory(libs/SDL3)
    target_include_directories(moe_audio_includes INTERFACE
        ${CMAKE_SOURCE_DIR}/libs/SDL3/include
    )
endif()

# MoePack
if(MOE_AUDIO_BUNDLED_MOEPACK)
    set(MOE_BUILD_STATIC ON)
    add_subdirectory(libs/MoePack)
    target_include_directories(moe_audio_includes INTERFACE
        ${CMAKE_SOURCE_DIR}/libs/MoePack/MoeUnpack
    )
endif()

# spdlog (header-only)
if(MOE_AUDIO_BUNDLED_SPDLOG)
    target_include_directories(moe_audio_includes INTERFACE
        ${CMAKE_SOURCE_DIR}/libs/spdlog/include
        ${CMAKE_SOURCE_DIR}/libs/spdlog/include/spdlog
    )
endif()

# nlohmann/json (header-only)
if(MOE_AUDIO_BUNDLED_JSON)
    target_include_directories(moe_audio_includes INTERFACE
        ${CMAKE_SOURCE_DIR}/libs/json/include
    )
endif()

# miniaudio — 始终 bundled (源码已编入 MOE_AUDIO_SOURCES)
target_include_directories(moe_audio_includes INTERFACE
    ${CMAKE_SOURCE_DIR}/libs/miniaudio
    ${CMAKE_SOURCE_DIR}/libs/miniaudio/extras
)


add_library(moe_audio_compile_options INTERFACE)
if(MSVC)
    target_compile_options(moe_audio_compile_options INTERFACE
        /utf-8
        /D_UNICODE
        /DUNICODE
        /MP  # 多处理器编译
    )
else()
    target_compile_options(moe_audio_compile_options INTERFACE
        -finput-charset=UTF-8
        -fexec-charset=UTF-8
    )
    target_compile_definitions(moe_audio_compile_options INTERFACE
        _LARGEFILE64_SOURCE
        _FILE_OFFSET_BITS=64
    )
endif()


# 添加子项目
add_subdirectory(src)

# 添加测试 (上层可设 MOE_AUDIO_BUILD_TESTS=OFF 跳过)
if(MOE_AUDIO_BUILD_TESTS)
    add_subdirectory(test)
endif()
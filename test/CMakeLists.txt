# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 jkgwj

# test/CMakeLists.txt — moe_audio 测试可执行文件
# 在根 CMakeLists.txt 中添加: add_subdirectory(test)

set(TEST_NAME moe_audio_test)

set(TEST_SOURCES
    test_effect.cpp
)

add_executable(${TEST_NAME} ${TEST_SOURCES})

target_link_libraries(${TEST_NAME} PRIVATE
    moe_audio
    moe_audio_includes
    moe_audio_compile_options
)

# --- 编译定义 ---
target_compile_definitions(${TEST_NAME} PRIVATE
    SDL_MAIN_USE_CALLBACKS
)

# 设置调试工作目录为项目根目录 (确保 res/audio_manifest.json 相对路径正确)
set_target_properties(${TEST_NAME} PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)

# ======== C API 冒烟测试（c_api_smoke.cpp，验证 moe_audio_c.h 的 C 接口） ========

set(C_SMOKE_NAME moe_audio_c_smoke)

add_executable(${C_SMOKE_NAME}
    c_api_smoke.cpp
)

target_link_libraries(${C_SMOKE_NAME} PRIVATE
    moe_audio
    moe_audio_includes
    moe_audio_compile_options
    SDL3::SDL3
)

set_target_properties(${C_SMOKE_NAME} PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)

# ======== 资源淘汰与写者串行化测试（test_eviction.cpp，C++） ========

set(EVICT_NAME moe_audio_eviction_test)

add_executable(${EVICT_NAME}
    test_eviction.cpp
)

target_link_libraries(${EVICT_NAME} PRIVATE
    moe_audio
    moe_audio_includes
    moe_audio_compile_options
    SDL3::SDL3
)

set_target_properties(${EVICT_NAME} PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)

# ======== 随机跳转播放测试（test_seek.cpp，C++） ========

set(SEEK_NAME moe_audio_seek_test)

add_executable(${SEEK_NAME}
    test_seek.cpp
)

target_link_libraries(${SEEK_NAME} PRIVATE
    moe_audio
    moe_audio_includes
    moe_audio_compile_options
    SDL3::SDL3
)

set_target_properties(${SEEK_NAME} PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)

# ======== 源采样率到设备采样率的重采样测试（test_resample.cpp，C++） ========

set(RESAMPLE_NAME moe_audio_resample_test)

add_executable(${RESAMPLE_NAME}
    test_resample.cpp
)

target_link_libraries(${RESAMPLE_NAME} PRIVATE
    moe_audio
    moe_audio_includes
    moe_audio_compile_options
    SDL3::SDL3
)

set_target_properties(${RESAMPLE_NAME} PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)

# ======== 预取引擎独立单元测试（test_prefetch.cpp，C++） ========

set(PREFETCH_NAME moe_audio_prefetch_test)

add_executable(${PREFETCH_NAME}
    test_prefetch.cpp
)

target_link_libraries(${PREFETCH_NAME} PRIVATE
    moe_audio
    moe_audio_includes
    moe_audio_compile_options
    SDL3::SDL3
)

set_target_properties(${PREFETCH_NAME} PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)

# ======== 资源注册表热更新 / 引擎硬重启测试（test_reload.cpp，C++） ========

set(RELOAD_NAME moe_audio_reload_test)

add_executable(${RELOAD_NAME}
    test_reload.cpp
)

target_link_libraries(${RELOAD_NAME} PRIVATE
    moe_audio
    moe_audio_includes
    moe_audio_compile_options
    SDL3::SDL3
)

set_target_properties(${RELOAD_NAME} PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)

# ======== 测试资源同步（构建时复制 res/ 到输出目录） ========
# copy_directory_if_different（CMake ≥ 3.26）：仅复制有变化的文件，
# 避免 114MB 资源每次构建全量拷贝。
if(EXISTS "${CMAKE_SOURCE_DIR}/res")
    add_custom_target(moe_audio_sync_res ALL
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
                "${CMAKE_SOURCE_DIR}/res"
                "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/res"
        COMMENT "同步 res/ -> 输出目录"
        VERBATIM
    )

    # 构建任一测试 target 时先同步 res（不只依赖 ALL_BUILD）
    if(TARGET moe_audio_sync_res)
        foreach(_test_target
                ${TEST_NAME}
                ${C_SMOKE_NAME}
                ${EVICT_NAME}
                ${SEEK_NAME}
                ${RESAMPLE_NAME}
                ${PREFETCH_NAME}
                ${RELOAD_NAME})
            if(TARGET ${_test_target})
                add_dependencies(${_test_target} moe_audio_sync_res)
            endif()
        endforeach()
    endif()
endif()

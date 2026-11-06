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

# ─── C API 冒烟测试（c_api_smoke.cpp，验证 moe_audio_c.h 门面）───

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

# ─── 资源淘汰与写者串行化测试（test_eviction.cpp，C++）───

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

# ─── 随机跳转播放测试（test_seek.cpp，C++）───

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

# ─── 源率→设备率重采样测试（test_resample.cpp，C++）───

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

# ─── prefetch 引擎独立单测（test_prefetch.cpp，C++）───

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

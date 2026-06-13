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

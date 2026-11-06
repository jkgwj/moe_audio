
#--- 子模块 (条件化: 上层已有则跳过编译) ---
if(MOE_AUDIO_BUNDLED_LL_MOE_LOG)
    add_subdirectory(ll_moe_log)
endif()
if(MOE_AUDIO_BUNDLED_TIMER)
    add_subdirectory(timer)
endif()

set(MOE_AUDIO_SOURCES
    # audio 模块核心
    moe_audio.cpp
    moe_audio_c.cpp
    engine/audio_engine.cpp
    engine/audio_command.cpp
    engine/effect_chain.cpp

    # audio 数据
    engine/audio_data/pcm_audio_data.cpp
    engine/audio_data/file_stream_audio.cpp
    engine/audio_data/generated_audio.cpp
    engine/audio_data/network_stream_audio.cpp
    engine/audio_data/packaged_stream_audio.cpp
    engine/audio_data/stream_prefetch_engine.cpp
    engine/audio_data/stream_playback_source.cpp

    # audio 音效
    engine/effects/echo_effect.cpp
    engine/effects/reverb_effect.cpp
    engine/effects/lowpass_effect.cpp
    engine/effects/highpass_effect.cpp
    engine/effects/pitch_effect.cpp
    engine/effects/fade_in_effect.cpp
    engine/effects/fade_out_effect.cpp

    # data 模块
    audio_data_manager/audio_data_manager.cpp
    audio_data_manager/audio_resource_manifest.cpp
    audio_data_manager/moe_decoder.cpp
    audio_data_manager/libs_impl/miniaudio_impl.c
    audio_data_manager/libs_impl/stb_vorbis_impl.c

    # 封包抽象层
    pack/pack_registry.cpp
)

# moe-pack 适配器（条件化：关闭后引擎不含任何 moe-pack/libsodium 依赖）
if(MOE_AUDIO_ENABLE_MOEPACK)
    list(APPEND MOE_AUDIO_SOURCES
        pack_adapters/moepack/moe_pack_provider.cpp
    )
endif()

if(MOE_BUILD_STATIC)
    add_library(${CMAKE_PROJECT_NAME} STATIC ${MOE_AUDIO_SOURCES})
else()
    add_library(${CMAKE_PROJECT_NAME} SHARED ${MOE_AUDIO_SOURCES})
endif()

# --- C API 导出宏（moe_audio_c.h 的 MOE_AUDIO_API 三态）---
# 静态库：库与消费方都不做符号修饰（PUBLIC 传播给消费方）
# 共享库：仅构建侧 dllexport（PRIVATE，勿 PUBLIC——消费方会被错误地
#         声明 dllexport 而非 dllimport）；消费方不定义任何宏，
#         Windows 下头文件自动走 dllimport 分支
if(MOE_BUILD_STATIC)
    target_compile_definitions(${CMAKE_PROJECT_NAME} PUBLIC MOE_AUDIO_STATIC)
else()
    target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE MOE_AUDIO_EXPORTS)
endif()


# --- 依赖 ---
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE
    moe_audio_includes
    moe_audio_compile_options
    timer
    ll_moe_log
    SDL3::SDL3
)

# moe-pack 适配器需要链接 MoeUnpack
if(MOE_AUDIO_ENABLE_MOEPACK)
    target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE
        MoeUnpack
    )
    target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
        MOE_AUDIO_ENABLE_MOEPACK
    )
endif()

# --- 编译定义 ---
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    SDL_MAIN_USE_CALLBACKS
)

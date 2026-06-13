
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
    engine/audio_engine.cpp
    engine/audio_command.cpp
    engine/effect_chain.cpp

    # audio 数据
    engine/audio_data/pcm_audio_data.cpp
    engine/audio_data/file_stream_audio.cpp
    engine/audio_data/generated_audio.cpp
    engine/audio_data/network_stream_audio.cpp
    engine/audio_data/moe_stream_audio.cpp
    engine/audio_data/moe_share_stream_audio.cpp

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
)

if(MOE_BUILD_STATIC)
    add_library(${CMAKE_PROJECT_NAME} STATIC ${MOE_AUDIO_SOURCES})
else()
    add_library(${CMAKE_PROJECT_NAME} SHARED ${MOE_AUDIO_SOURCES})
endif()


# --- 依赖 ---
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE
    moe_audio_includes
    moe_audio_compile_options
    timer
    ll_moe_log
    SDL3::SDL3
    MoeUnpack
)

# --- 编译定义 ---
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    SDL_MAIN_USE_CALLBACKS
)

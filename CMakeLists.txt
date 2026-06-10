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



# 设置头文件目录
add_library(global_includes INTERFACE)
target_include_directories(global_includes INTERFACE
    ${CMAKE_SOURCE_DIR}/include  # 主项目头文件目录
    ${CMAKE_SOURCE_DIR}/include/ll_moe_log # ll_moe_log模块头文件目录
    ${CMAKE_SOURCE_DIR}/libs/SDL3/include  # SDL_image头文件目录
    ${CMAKE_SOURCE_DIR}/libs/MoePack/MoeUnpack  # MoeUNPack头文件目录
    
    # miniaudio头文件目录
    ${CMAKE_SOURCE_DIR}/libs/miniaudio # miniaudio头文件目录
    ${CMAKE_SOURCE_DIR}/libs/miniaudio/extras # miniaudio/extras头文件目录
     # spdlog头文件目录
    ${CMAKE_SOURCE_DIR}/libs/spdlog/include
    ${CMAKE_SOURCE_DIR}/libs/spdlog/include/spdlog
    # json头文件目录
    ${CMAKE_SOURCE_DIR}/libs/json/include
)


# -------------------- 第三方库 ------------------------
add_subdirectory(libs/SDL3)
set(MOE_BUILD_STATIC ON)
add_subdirectory(libs/MoePack)

# -------------------------------------------------------


# 全局编译选项
add_library(global_compile_options INTERFACE)
if(MSVC)
    target_compile_options(global_compile_options INTERFACE
        /utf-8
        /D_UNICODE
        /DUNICODE
        /MP  # 多处理器编译
    )
else()
    target_compile_options(global_compile_options INTERFACE
        -finput-charset=UTF-8
        -fexec-charset=UTF-8
    )
    target_compile_definitions(global_compile_options INTERFACE
        _LARGEFILE64_SOURCE
        _FILE_OFFSET_BITS=64
    )
endif()


# 添加子项目
add_subdirectory(src)
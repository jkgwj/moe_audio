# 设置模块名称
set(MODULE_NAME timer)


# 手动列出源文件
set(MODULE_SOURCES
    timer.cpp
)


# 创建动态库
add_library(${MODULE_NAME} STATIC
     ${MODULE_SOURCES}
)

# 链接依赖库
target_link_libraries(${MODULE_NAME}
    PRIVATE
        	   
    PUBLIC
        global_compile_options
        global_includes   

)
# 设置模块名称
set(MODULE_NAME ll_moe_log)


# 手动列出源文件
set(MODULE_SOURCES
    LL_MOE_LOG.cpp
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
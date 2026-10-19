cmake_minimum_required(VERSION 3.24)
project(yiamusic_plugin_sample C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(MSVC)
    add_compile_options(/utf-8)
endif()

# 开发包是自包含目录：sample/ 的上一级就是 plugin-dev 根
get_filename_component(YIA_DEV_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
if(EXISTS "${YIA_DEV_ROOT}/include/sdk")
    set(YIA_SDK_INCLUDE "${YIA_DEV_ROOT}/include/sdk")
else()
    set(YIA_SDK_INCLUDE "${YIA_DEV_ROOT}/../sdk")
endif()
list(APPEND CMAKE_PREFIX_PATH "${YIA_DEV_ROOT}")


set(YIA_HELLO_SRC hello_plugin.c)
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/hello_plugin.c")
    set(YIA_HELLO_SRC ../hello_plugin.c)
endif()
add_library(sample_plugin SHARED ${YIA_HELLO_SRC})
target_include_directories(sample_plugin PRIVATE "${YIA_SDK_INCLUDE}")
set_target_properties(sample_plugin PROPERTIES
    PREFIX ""
    OUTPUT_NAME "sample_plugin")

# 构建后直接放进 dev 的 plugins/，启动器就能加载
set(YIA_PLUGIN_DIR "${YIA_DEV_ROOT}/bin/plugins")
add_custom_command(TARGET sample_plugin POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${YIA_PLUGIN_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:sample_plugin>" "${YIA_PLUGIN_DIR}")

# yia_ui.h 节点/动画/点击示例
add_library(ui_demo SHARED ui_demo.c)
target_include_directories(ui_demo PRIVATE "${YIA_SDK_INCLUDE}")
set_target_properties(ui_demo PROPERTIES PREFIX "" OUTPUT_NAME "ui_demo")
add_custom_command(TARGET ui_demo POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${YIA_PLUGIN_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:ui_demo>" "${YIA_PLUGIN_DIR}")

message(STATUS "yiamusic plugin sample: headers only; no yiacore link")

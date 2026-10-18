cmake_minimum_required(VERSION 3.24)
project(yiamusic_plugin_sample C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(MSVC)
    add_compile_options(/utf-8)
endif()

# 开发包是自包含目录：sample/ 的上一级就是 plugin-dev 根
get_filename_component(YIA_DEV_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
list(APPEND CMAKE_PREFIX_PATH "${YIA_DEV_ROOT}")

find_package(yiacore CONFIG REQUIRED)

add_library(sample_plugin SHARED hello_plugin.c)
target_link_libraries(sample_plugin PRIVATE yia::yiacore)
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
target_link_libraries(ui_demo PRIVATE yia::yiacore)
set_target_properties(ui_demo PROPERTIES PREFIX "" OUTPUT_NAME "ui_demo")
add_custom_command(TARGET ui_demo POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${YIA_PLUGIN_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:ui_demo>" "${YIA_PLUGIN_DIR}")

if(WIN32)
    set(YIA_SAMPLE_EXE "${YIA_DEV_ROOT}/bin/yiamusic.exe")
else()
    set(YIA_SAMPLE_EXE "${YIA_DEV_ROOT}/bin/yiamusic")
endif()

# cmake --build build --target run 直接启动（会自动先构建插件）
add_custom_target(run
    COMMAND "${YIA_SAMPLE_EXE}"
    DEPENDS sample_plugin ui_demo
    WORKING_DIRECTORY "${YIA_DEV_ROOT}/bin")

message(STATUS "yiamusic dev root: ${YIA_DEV_ROOT}")
message(STATUS "build: cmake -S . -B build && cmake --build build")
message(STATUS "run:   cmake --build build --target run")

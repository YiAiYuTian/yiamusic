cmake_minimum_required(VERSION 3.24)

if(POLICY CMP0177)
    cmake_policy(SET CMP0177 NEW)
endif()

project(yiamusic
    VERSION 1.1.1
    DESCRIPTION "yiamusic - SDL3 GPU / FFmpeg / SDL3_ttf 极简音乐播放器"
    LANGUAGES C
)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    add_compile_options(/utf-8 /W4 /wd4115)
    set(CMAKE_VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
else()
    add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

option(YIA_ENABLE_TESTS "构建 CTest 单元测试" ON)

include(cmake/Dependencies.cmake)
include(cmake/Shaders.cmake)

add_subdirectory(src)

# 插件输出目录（examples 与 src 内的插件目标共用）
set(YIA_PLUGIN_OUTPUT_DIR "$<TARGET_FILE_DIR:yiamusic>/plugins")
add_subdirectory(examples)

if(YIA_ENABLE_TESTS)
    add_subdirectory(tests)
endif()

include(cmake/Install.cmake)

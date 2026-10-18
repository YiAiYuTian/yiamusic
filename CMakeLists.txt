cmake_minimum_required(VERSION 3.24)

if(POLICY CMP0177)
    cmake_policy(SET CMP0177 NEW)   # install(DESTINATION ".") 统一归一化
endif()

project(yiamusic
    VERSION 1.1.1
    DESCRIPTION "yiamusic - SDL3 GPU / FFmpeg / SDL3_ttf 极简音乐播放器"
    LANGUAGES C
)

# ============================================================
# 全局编译设置
# ============================================================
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

# ============================================================
# 依赖：Windows 走 vcpkg 导入树；Linux 走 pkg-config
# ============================================================
if(WIN32)
    if(NOT DEFINED VCPKG_INSTALLED_DIR)
        if(DEFINED ENV{VCPKG_ROOT})
            set(YIA_VCPKG_ROOT "$ENV{VCPKG_ROOT}")
        else()
            set(YIA_VCPKG_ROOT "D:/VSproject/ThirdParty/vcpkg/vcpkg")
        endif()
        set(VCPKG_INSTALLED_DIR "${YIA_VCPKG_ROOT}/installed")
    endif()
    if(NOT DEFINED VCPKG_TARGET_TRIPLET)
        set(VCPKG_TARGET_TRIPLET "x64-windows")
    endif()

    set(YIA_VCPKG_DIR "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}")
    set(YIA_INC "${YIA_VCPKG_DIR}/include")
    set(YIA_LIB "${YIA_VCPKG_DIR}/lib")
    set(YIA_BIN "${YIA_VCPKG_DIR}/bin")
    set(YIA_DLIB "${YIA_VCPKG_DIR}/debug/lib")
    set(YIA_DBIN "${YIA_VCPKG_DIR}/debug/bin")

    # yia_import_dll_target(<目标名> <头文件目录> <release lib> <release dll> <debug lib> <debug dll>)
    function(yia_import_dll_target TARGET_NAME INCLUDE_DIR REL_LIB REL_DLL DBG_LIB DBG_DLL)
        add_library(${TARGET_NAME} SHARED IMPORTED)
        if(EXISTS "${DBG_LIB}" AND EXISTS "${DBG_DLL}")
            set_target_properties(${TARGET_NAME} PROPERTIES
                IMPORTED_LOCATION_DEBUG "${DBG_DLL}"
                IMPORTED_IMPLIB_DEBUG "${DBG_LIB}")
        else()
            set_target_properties(${TARGET_NAME} PROPERTIES
                IMPORTED_LOCATION_DEBUG "${REL_DLL}"
                IMPORTED_IMPLIB_DEBUG "${REL_LIB}")
        endif()
        set_target_properties(${TARGET_NAME} PROPERTIES
            INTERFACE_INCLUDE_DIRECTORIES "${INCLUDE_DIR}"
            IMPORTED_LOCATION_RELEASE "${REL_DLL}"
            IMPORTED_IMPLIB_RELEASE "${REL_LIB}"
            IMPORTED_LOCATION_MINSIZEREL "${REL_DLL}"
            IMPORTED_IMPLIB_MINSIZEREL "${REL_LIB}"
            IMPORTED_LOCATION_RELWITHDEBINFO "${REL_DLL}"
            IMPORTED_IMPLIB_RELWITHDEBINFO "${REL_LIB}")
    endfunction()

    yia_import_dll_target(SDL3::SDL3
        "${YIA_INC}" "${YIA_LIB}/SDL3.lib" "${YIA_BIN}/SDL3.dll"
        "${YIA_DLIB}/SDL3.lib" "${YIA_DBIN}/SDL3.dll")
    yia_import_dll_target(FFmpeg::avformat
        "${YIA_INC}" "${YIA_LIB}/avformat.lib" "${YIA_BIN}/avformat-63.dll"
        "${YIA_DLIB}/avformat.lib" "${YIA_DBIN}/avformat-63.dll")
    yia_import_dll_target(FFmpeg::avcodec
        "${YIA_INC}" "${YIA_LIB}/avcodec.lib" "${YIA_BIN}/avcodec-63.dll"
        "${YIA_DLIB}/avcodec.lib" "${YIA_DBIN}/avcodec-63.dll")
    yia_import_dll_target(FFmpeg::swresample
        "${YIA_INC}" "${YIA_LIB}/swresample.lib" "${YIA_BIN}/swresample-7.dll"
        "${YIA_DLIB}/swresample.lib" "${YIA_DBIN}/swresample-7.dll")
    yia_import_dll_target(FFmpeg::swscale
        "${YIA_INC}" "${YIA_LIB}/swscale.lib" "${YIA_BIN}/swscale-10.dll"
        "${YIA_DLIB}/swscale.lib" "${YIA_DBIN}/swscale-10.dll")
    yia_import_dll_target(FFmpeg::avutil
        "${YIA_INC}" "${YIA_LIB}/avutil.lib" "${YIA_BIN}/avutil-61.dll"
        "${YIA_DLIB}/avutil.lib" "${YIA_DBIN}/avutil-61.dll")
    yia_import_dll_target(freetype
        "${YIA_INC}" "${YIA_LIB}/freetype.lib" "${YIA_BIN}/freetype.dll"
        "${YIA_DLIB}/freetyped.lib" "${YIA_DBIN}/freetyped.dll")
    yia_import_dll_target(SDL3_ttf::SDL3_ttf
        "${YIA_INC}" "${YIA_LIB}/SDL3_ttf.lib" "${YIA_BIN}/SDL3_ttf.dll"
        "${YIA_DLIB}/SDL3_ttf.lib" "${YIA_DBIN}/SDL3_ttf.dll")

    set(YIA_SDL3 SDL3::SDL3)
    set(YIA_SDL3_TTF SDL3_ttf::SDL3_ttf)
    set(YIA_AVFORMAT FFmpeg::avformat)
    set(YIA_AVCODEC FFmpeg::avcodec)
    set(YIA_SWRESAMPLE FFmpeg::swresample)
    set(YIA_SWSCALE FFmpeg::swscale)
    set(YIA_AVUTIL FFmpeg::avutil)
    set(YIA_FREETYPE freetype)
    set(YIA_PLATFORM_LIBS d3dcompiler dwmapi dbghelp)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(YIA_SDL3 REQUIRED IMPORTED_TARGET sdl3)
    pkg_check_modules(YIA_SDL3_TTF REQUIRED IMPORTED_TARGET sdl3-ttf)
    pkg_check_modules(YIA_AVFORMAT REQUIRED IMPORTED_TARGET libavformat)
    pkg_check_modules(YIA_AVCODEC REQUIRED IMPORTED_TARGET libavcodec)
    pkg_check_modules(YIA_SWRESAMPLE REQUIRED IMPORTED_TARGET libswresample)
    pkg_check_modules(YIA_SWSCALE REQUIRED IMPORTED_TARGET libswscale)
    pkg_check_modules(YIA_AVUTIL REQUIRED IMPORTED_TARGET libavutil)
    pkg_check_modules(YIA_FREETYPE REQUIRED IMPORTED_TARGET freetype2)
    pkg_check_modules(YIA_DBUS IMPORTED_TARGET dbus-1)
    set(YIA_SDL3 PkgConfig::YIA_SDL3)
    set(YIA_SDL3_TTF PkgConfig::YIA_SDL3_TTF)
    set(YIA_AVFORMAT PkgConfig::YIA_AVFORMAT)
    set(YIA_AVCODEC PkgConfig::YIA_AVCODEC)
    set(YIA_SWRESAMPLE PkgConfig::YIA_SWRESAMPLE)
    set(YIA_SWSCALE PkgConfig::YIA_SWSCALE)
    set(YIA_AVUTIL PkgConfig::YIA_AVUTIL)
    set(YIA_FREETYPE PkgConfig::YIA_FREETYPE)
    set(YIA_PLATFORM_LIBS m dl pthread)
    if(YIA_DBUS_FOUND)
        list(APPEND YIA_PLATFORM_LIBS PkgConfig::YIA_DBUS)
        message(STATUS "MPRIS: 启用（libdbus-1 ${YIA_DBUS_VERSION}）")
    else()
        message(STATUS "MPRIS: 未找到 libdbus-1，Linux 媒体键将不可用")
    endif()
endif()

# ============================================================
# 着色器：Windows 生成 DXBC；Linux 用 glslangValidator 生成 SPIR-V
# 两个头文件导出相同接口（yia_dxbc_entry / yia_dxbc_lookup）
# ============================================================
set(YIA_SHADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders")
set(YIA_GEN_INCLUDE "${CMAKE_CURRENT_BINARY_DIR}/gen/include")
file(GLOB YIA_SHADER_SRCS "${YIA_SHADER_DIR}/*.hlsl")

add_custom_target(gen_shaders ALL)

if(WIN32)
    add_executable(shader_compile tools/shader_compile.c)
    target_link_libraries(shader_compile PRIVATE d3dcompiler)
    add_custom_command(OUTPUT "${YIA_GEN_INCLUDE}/shaders_dxbc.h"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${YIA_GEN_INCLUDE}"
        COMMAND $<TARGET_FILE:shader_compile> "${YIA_GEN_INCLUDE}/shaders_dxbc.h" "${YIA_SHADER_DIR}"
        DEPENDS ${YIA_SHADER_SRCS} shader_compile
        COMMENT "预编译 HLSL -> DXBC -> gen/include/shaders_dxbc.h")
    add_custom_target(gen_shaders_dxbc DEPENDS "${YIA_GEN_INCLUDE}/shaders_dxbc.h")
    add_dependencies(gen_shaders gen_shaders_dxbc)
    set(YIA_D3DCOMPILER_DLL "$ENV{SystemRoot}/System32/d3dcompiler_47.dll")
    string(REPLACE "\\" "/" YIA_D3DCOMPILER_DLL "${YIA_D3DCOMPILER_DLL}")
else()
    find_program(GLSLANG_VALIDATOR NAMES glslangValidator glslang)
    if(NOT GLSLANG_VALIDATOR)
        message(FATAL_ERROR
            "未找到 glslangValidator。Linux 构建需要它把 HLSL 编译成 SPIR-V：\n"
            "  Ubuntu/Debian: sudo apt install glslang-tools\n"
            "  Fedora: sudo dnf install glslang\n"
            "或设置 -DGLSLANG_VALIDATOR=/path/to/glslangValidator")
    endif()
    add_custom_command(OUTPUT "${YIA_GEN_INCLUDE}/shaders_spirv.h"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${YIA_GEN_INCLUDE}"
        COMMAND "${CMAKE_COMMAND}"
                "-DGLSLANG=${GLSLANG_VALIDATOR}"
                "-DSHADER_DIR=${YIA_SHADER_DIR}"
                "-DOUT=${YIA_GEN_INCLUDE}/shaders_spirv.h"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GenSpirv.cmake"
        DEPENDS ${YIA_SHADER_SRCS} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GenSpirv.cmake"
        COMMENT "编译 HLSL -> SPIR-V -> gen/include/shaders_spirv.h")
    add_custom_target(gen_shaders_spirv DEPENDS "${YIA_GEN_INCLUDE}/shaders_spirv.h")
    add_dependencies(gen_shaders gen_shaders_spirv)
endif()

# ============================================================
# 核心库
# ============================================================
add_library(yiacore SHARED
    src/app/app.c
    src/app/plugins.c
    src/app/window_frame.c
    src/app/theme.c
    src/app/track_meta.c
    src/app/media_keys.c
    src/app/app_state.c
    src/app/single_instance.c
    src/app/crash_handler.c
    src/app/desktop_lyrics.c
    src/app/core_entry.c
    src/audio/audio_decoder.c
    src/audio/audio_player.c
    src/audio/audio_eq.c
    src/audio/audio_fft.c
    src/audio/lyrics.c
    src/render/render_gpu.c
    src/render/render_text.c
    src/utils/utils.c
    src/utils/logger.c
    src/utils/memory.c
    src/config/config.c
    src/config/settings.c
)

target_include_directories(yiacore PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/sdk"
    "${YIA_GEN_INCLUDE}")
target_compile_definitions(yiacore PRIVATE YIA_LOGGER_BUILD)
if(YIA_DBUS_FOUND)
    target_compile_definitions(yiacore PRIVATE YIA_HAVE_DBUS=1)
endif()
add_dependencies(yiacore gen_shaders)

target_link_libraries(yiacore PRIVATE
    ${YIA_SDL3}
    ${YIA_AVFORMAT}
    ${YIA_AVCODEC}
    ${YIA_SWRESAMPLE}
    ${YIA_SWSCALE}
    ${YIA_AVUTIL}
    ${YIA_SDL3_TTF}
    ${YIA_FREETYPE}
    ${YIA_PLATFORM_LIBS})

# 薄启动器：加载 yiacore 并调用 yia_core_entry
set(YIA_APP_SOURCES src/main.c)
if(WIN32)
    list(APPEND YIA_APP_SOURCES src/yiamusic.rc)
endif()
add_executable(yiamusic ${YIA_APP_SOURCES})
target_include_directories(yiamusic PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/sdk")
if(WIN32)
    set_target_properties(yiamusic PROPERTIES
        WIN32_EXECUTABLE "$<$<NOT:$<CONFIG:Debug>>:TRUE>")
else()
    set_target_properties(yiacore PROPERTIES INSTALL_RPATH "$ORIGIN")
    set_target_properties(yiamusic PROPERTIES INSTALL_RPATH "$ORIGIN")
endif()

# 运行期插件目录布局差异：Windows 为 plugins/*.dll，Linux 为 plugins/*.so
if(WIN32)
    set(YIA_PLUGIN_OUTPUT_DIR "$<TARGET_FILE_DIR:yiamusic>/plugins")
else()
    set(YIA_PLUGIN_OUTPUT_DIR "$<TARGET_FILE_DIR:yiamusic>/plugins")
endif()

# ============================================================
# Windows 运行时 DLL 部署
# ============================================================
if(WIN32)
    set(YIA_DEP_DLLS_RELEASE
        "${YIA_BIN}/z.dll" "${YIA_BIN}/bz2.dll" "${YIA_BIN}/libpng16.dll"
        "${YIA_BIN}/brotlidec.dll" "${YIA_BIN}/brotlicommon.dll")
    set(YIA_DEP_DLLS_DEBUG
        "${YIA_DBIN}/zd.dll" "${YIA_DBIN}/bz2d.dll" "${YIA_DBIN}/libpng16d.dll"
        "${YIA_DBIN}/brotlidec.dll" "${YIA_DBIN}/brotlicommon.dll")

    add_custom_command(TARGET yiamusic POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3>"
            "$<TARGET_FILE:FFmpeg::avformat>"
            "$<TARGET_FILE:FFmpeg::avcodec>"
            "$<TARGET_FILE:FFmpeg::swresample>"
            "$<TARGET_FILE:FFmpeg::avutil>"
            "$<TARGET_FILE:freetype>"
            "$<TARGET_FILE:SDL3_ttf::SDL3_ttf>"
            "$<IF:$<CONFIG:Debug>,${YIA_DEP_DLLS_DEBUG},${YIA_DEP_DLLS_RELEASE}>"
            "$<TARGET_FILE_DIR:yiamusic>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${YIA_D3DCOMPILER_DLL}"
            "$<TARGET_FILE_DIR:yiamusic>"
        COMMAND_EXPAND_LISTS)
endif()

# ============================================================
# 内置 UI 插件
# ============================================================
add_library(builtin_ui SHARED
    src/plugins/builtin_ui.c
    src/plugins/ui_theme.c
    src/plugins/ui_draw.c
    src/plugins/ui_panels.c
    src/plugins/ui_settings.c
    src/plugins/ui_layout.c)
target_include_directories(builtin_ui PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/sdk" "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(builtin_ui PRIVATE YIA_LOGGER_DLL_IMPORT)
if(WIN32)
    target_link_libraries(builtin_ui PRIVATE "$<TARGET_LINKER_FILE:yiacore>")
else()
    target_link_libraries(builtin_ui PRIVATE yiacore)
    set_target_properties(builtin_ui PROPERTIES PREFIX "")
endif()
add_dependencies(builtin_ui yiacore)
set_target_properties(builtin_ui PROPERTIES OUTPUT_NAME "builtin_ui")

add_custom_command(TARGET builtin_ui POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${YIA_PLUGIN_OUTPUT_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:builtin_ui>" "${YIA_PLUGIN_OUTPUT_DIR}")

# ============================================================
# 示例：日志 demo + 示例插件
# ============================================================
add_executable(logger_demo examples/logger_demo.c src/utils/logger.c)
target_include_directories(logger_demo PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
set_target_properties(logger_demo PROPERTIES WIN32_EXECUTABLE FALSE)

add_library(hello_plugin SHARED examples/hello_plugin.c)
target_include_directories(hello_plugin PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/sdk" "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(NOT WIN32)
    set_target_properties(hello_plugin PROPERTIES PREFIX "")
endif()
set_target_properties(hello_plugin PROPERTIES OUTPUT_NAME "hello_plugin")
add_dependencies(hello_plugin yiacore)
add_custom_command(TARGET hello_plugin POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${YIA_PLUGIN_OUTPUT_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:hello_plugin>" "${YIA_PLUGIN_OUTPUT_DIR}")

# ============================================================
# 单元测试
# ============================================================
if(YIA_ENABLE_TESTS)
    include(CTest)
    if(BUILD_TESTING)
        add_executable(yia_tests
            tests/test_main.c
            src/utils/utils.c
            src/utils/memory.c
            src/utils/logger.c
            src/config/config.c
            src/config/settings.c
            src/app/theme.c
            src/audio/lyrics.c)
        target_include_directories(yia_tests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
            "${CMAKE_CURRENT_SOURCE_DIR}/sdk")
        target_link_libraries(yia_tests PRIVATE ${YIA_SDL3} ${YIA_PLATFORM_LIBS})
        add_test(NAME yia_tests COMMAND yia_tests)
    endif()
endif()

# ============================================================
# install：runtime / dev 两个组件
#   runtime：启动器 + 引擎 + 插件 + 文档
#   dev    ：SDK 头 + 导入库/CMake config + 示例 + 插件开发文档
# ============================================================
include(CMakePackageConfigHelpers)
include(GNUInstallDirs)

if(WIN32)
    set(YIA_RUNTIME_DIR "bin")
    set(YIA_PLUGIN_DIR "bin/plugins")
else()
    # Linux 运行时与 Windows 一样是扁平目录：yiamusic + libyiacore.so + plugins/
    set(YIA_RUNTIME_DIR ".")
    set(YIA_PLUGIN_DIR "plugins")
endif()
set(YIA_DEV_PREFIX "plugin-dev")

install(TARGETS yiamusic yiacore
    RUNTIME DESTINATION "${YIA_RUNTIME_DIR}" COMPONENT runtime
    LIBRARY DESTINATION "${YIA_RUNTIME_DIR}" COMPONENT runtime)
install(TARGETS builtin_ui
    RUNTIME DESTINATION "${YIA_PLUGIN_DIR}" COMPONENT runtime
    LIBRARY DESTINATION "${YIA_PLUGIN_DIR}" COMPONENT runtime)
install(FILES README.md yiamusic.ini LICENSE
    DESTINATION "${YIA_RUNTIME_DIR}"
    COMPONENT runtime)
install(FILES docs/MUSIC_README.txt
    DESTINATION "${YIA_RUNTIME_DIR}/music"
    RENAME README.txt
    COMPONENT runtime)
if(UNIX)
    install(FILES licenses/LINUX-THIRD-PARTY.txt
        DESTINATION "${YIA_RUNTIME_DIR}/licenses"
        COMPONENT runtime)
endif()

if(WIN32)
    install(FILES
        "$<TARGET_FILE_DIR:yiamusic>/SDL3.dll"
        "$<TARGET_FILE_DIR:yiamusic>/SDL3_ttf.dll"
        "$<TARGET_FILE_DIR:yiamusic>/freetype.dll"
        "$<TARGET_FILE_DIR:yiamusic>/avformat-63.dll"
        "$<TARGET_FILE_DIR:yiamusic>/avcodec-63.dll"
        "$<TARGET_FILE_DIR:yiamusic>/avutil-61.dll"
        "$<TARGET_FILE_DIR:yiamusic>/swresample-7.dll"
        "$<TARGET_FILE_DIR:yiamusic>/swscale-10.dll"
        DESTINATION bin COMPONENT runtime)
    install(FILES "${YIA_D3DCOMPILER_DLL}" DESTINATION bin COMPONENT runtime)
    install(FILES
        "${YIA_BIN}/z.dll" "${YIA_BIN}/bz2.dll" "${YIA_BIN}/libpng16.dll"
        "${YIA_BIN}/brotlidec.dll" "${YIA_BIN}/brotlicommon.dll"
        DESTINATION bin CONFIGURATIONS Release COMPONENT runtime)
    install(FILES
        "${YIA_DBIN}/zd.dll" "${YIA_DBIN}/bz2d.dll" "${YIA_DBIN}/libpng16d.dll"
        "${YIA_DBIN}/brotlidec.dll" "${YIA_DBIN}/brotlicommon.dll"
        DESTINATION bin CONFIGURATIONS Debug COMPONENT runtime)
endif()

# ---- 插件开发包（cmake --install --component dev） ----
# 目标：安装目录自身即可运行，且 sample/ 里 find_package + build + run 一条龙
install(TARGETS yiacore EXPORT yiacoreTargets
    ARCHIVE DESTINATION "${YIA_DEV_PREFIX}/lib" COMPONENT dev
    LIBRARY DESTINATION "${YIA_DEV_PREFIX}/lib" COMPONENT dev
    RUNTIME DESTINATION "${YIA_DEV_PREFIX}/bin" COMPONENT dev)

install(TARGETS yiamusic
    RUNTIME DESTINATION "${YIA_DEV_PREFIX}/bin" COMPONENT dev)
install(TARGETS builtin_ui hello_plugin
    RUNTIME DESTINATION "${YIA_DEV_PREFIX}/bin/plugins" COMPONENT dev
    LIBRARY DESTINATION "${YIA_DEV_PREFIX}/bin/plugins" COMPONENT dev)
install(FILES yiamusic.ini README.md LICENSE
    DESTINATION "${YIA_DEV_PREFIX}/bin" COMPONENT dev)
install(FILES sdk/yia_plugin.h sdk/yia_ui.h
    DESTINATION "${YIA_DEV_PREFIX}/include/sdk" COMPONENT dev)
install(FILES docs/PLUGIN_DEVELOPMENT.md
    DESTINATION "${YIA_DEV_PREFIX}/docs" COMPONENT dev)
install(FILES examples/hello_plugin.c
              examples/plugin-dev/CMakeLists.txt
              examples/plugin-dev/ui_demo.c
    DESTINATION "${YIA_DEV_PREFIX}/sample" COMPONENT dev)

install(EXPORT yiacoreTargets
    FILE yiacoreTargets.cmake
    NAMESPACE yia::
    DESTINATION "${YIA_DEV_PREFIX}/lib/cmake/yiacore"
    COMPONENT dev)
configure_package_config_file(
    cmake/yiacoreConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/yiacoreConfig.cmake"
    INSTALL_DESTINATION "${YIA_DEV_PREFIX}/lib/cmake/yiacore")
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/yiacoreConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/yiacoreConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/yiacoreConfigVersion.cmake"
    DESTINATION "${YIA_DEV_PREFIX}/lib/cmake/yiacore"
    COMPONENT dev)

# dev/bin 要能直接运行：补齐运行时依赖
if(WIN32)
    install(FILES
        "$<TARGET_FILE_DIR:yiamusic>/SDL3.dll"
        "$<TARGET_FILE_DIR:yiamusic>/SDL3_ttf.dll"
        "$<TARGET_FILE_DIR:yiamusic>/freetype.dll"
        "$<TARGET_FILE_DIR:yiamusic>/harfbuzz.dll"
        "$<TARGET_FILE_DIR:yiamusic>/avformat-63.dll"
        "$<TARGET_FILE_DIR:yiamusic>/avcodec-63.dll"
        "$<TARGET_FILE_DIR:yiamusic>/avutil-61.dll"
        "$<TARGET_FILE_DIR:yiamusic>/swresample-7.dll"
        "$<TARGET_FILE_DIR:yiamusic>/swscale-10.dll"
        "$<TARGET_FILE_DIR:yiamusic>/plutosvg.dll"
        "$<TARGET_FILE_DIR:yiamusic>/plutovg.dll"
        DESTINATION "${YIA_DEV_PREFIX}/bin" COMPONENT dev)
    install(FILES "${YIA_D3DCOMPILER_DLL}"
        DESTINATION "${YIA_DEV_PREFIX}/bin" COMPONENT dev)
    install(FILES
        "${YIA_BIN}/z.dll" "${YIA_BIN}/bz2.dll" "${YIA_BIN}/libpng16.dll"
        "${YIA_BIN}/brotlidec.dll" "${YIA_BIN}/brotlicommon.dll"
        DESTINATION "${YIA_DEV_PREFIX}/bin" CONFIGURATIONS Release COMPONENT dev)
else()
    install(FILES "$<TARGET_FILE:yiacore>"
        DESTINATION "${YIA_DEV_PREFIX}/bin" COMPONENT dev)
    install(FILES LICENSE
        DESTINATION "${YIA_DEV_PREFIX}/bin" COMPONENT dev)
    install(FILES licenses/LINUX-THIRD-PARTY.txt
        DESTINATION "${YIA_DEV_PREFIX}/bin/licenses" COMPONENT dev)
endif()

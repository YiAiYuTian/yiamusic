# yiamusic core library, launcher and built-in UI plugin


# ============================================================
# 核心库
# ============================================================
add_library(yiacore SHARED
    ${CMAKE_CURRENT_SOURCE_DIR}/app/app.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/plugins.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/window_frame.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/theme.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/track_meta.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/media_keys.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/app_state.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/single_instance.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/crash_handler.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/desktop_lyrics.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/core_entry.c
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/audio_decoder.c
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/audio_player.c
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/audio_eq.c
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/audio_fft.c
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/lyrics.c
    ${CMAKE_CURRENT_SOURCE_DIR}/render/render_gpu.c
    ${CMAKE_CURRENT_SOURCE_DIR}/render/render_text.c
    ${CMAKE_CURRENT_SOURCE_DIR}/utils/utils.c
    ${CMAKE_CURRENT_SOURCE_DIR}/utils/logger.c
    ${CMAKE_CURRENT_SOURCE_DIR}/utils/memory.c
    ${CMAKE_CURRENT_SOURCE_DIR}/config/config.c
    ${CMAKE_CURRENT_SOURCE_DIR}/config/settings.c
)

target_include_directories(yiacore PRIVATE
    "${PROJECT_SOURCE_DIR}/src"
    "${PROJECT_SOURCE_DIR}/sdk"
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
set(YIA_APP_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/main.c)
if(WIN32)
    list(APPEND YIA_APP_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/yiamusic.rc)
endif()
add_executable(yiamusic ${YIA_APP_SOURCES})
target_include_directories(yiamusic PRIVATE "${PROJECT_SOURCE_DIR}/sdk")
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
    ${CMAKE_CURRENT_SOURCE_DIR}/plugins/builtin_ui.c
    ${CMAKE_CURRENT_SOURCE_DIR}/plugins/ui_theme.c
    ${CMAKE_CURRENT_SOURCE_DIR}/plugins/ui_draw.c
    ${CMAKE_CURRENT_SOURCE_DIR}/plugins/ui_panels.c
    ${CMAKE_CURRENT_SOURCE_DIR}/plugins/ui_settings.c
    ${CMAKE_CURRENT_SOURCE_DIR}/plugins/ui_layout.c)
target_include_directories(builtin_ui PRIVATE
    "${PROJECT_SOURCE_DIR}/sdk" "${PROJECT_SOURCE_DIR}/src")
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


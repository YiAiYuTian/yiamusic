# yiamusic core modules and the final yiacore DLL facade

# Common module settings: internal code is hidden; only YIA_*_API symbols escape.
function(yia_module target)
    target_include_directories(${target} PRIVATE
        "${PROJECT_SOURCE_DIR}/src"
        "${PROJECT_SOURCE_DIR}/sdk"
        "${YIA_GEN_INCLUDE}")
    set_target_properties(${target} PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        C_VISIBILITY_PRESET hidden)
endfunction()

# ------------------------------------------------------------
# Static modules (implementation, never shipped as DLLs)
# ------------------------------------------------------------
add_library(yia_utils STATIC
    ${CMAKE_CURRENT_SOURCE_DIR}/utils/utils.c
    ${CMAKE_CURRENT_SOURCE_DIR}/utils/hash.c
    ${CMAKE_CURRENT_SOURCE_DIR}/utils/array.c
    ${CMAKE_CURRENT_SOURCE_DIR}/utils/std.c
    ${CMAKE_CURRENT_SOURCE_DIR}/utils/logger.c
    ${CMAKE_CURRENT_SOURCE_DIR}/utils/memory.c)
yia_module(yia_utils)
target_compile_definitions(yia_utils PRIVATE YIA_LOGGER_BUILD)
target_link_libraries(yia_utils PRIVATE ${YIA_SDL3})

add_library(yia_config STATIC
    ${CMAKE_CURRENT_SOURCE_DIR}/config/config.c
    ${CMAKE_CURRENT_SOURCE_DIR}/config/settings.c)
yia_module(yia_config)
target_link_libraries(yia_config PRIVATE yia_utils ${YIA_SDL3})

add_library(yia_audio STATIC
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/audio_decoder.c
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/audio_player.c
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/audio_eq.c
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/audio_fft.c
    ${CMAKE_CURRENT_SOURCE_DIR}/audio/lyrics.c)
yia_module(yia_audio)
target_link_libraries(yia_audio PRIVATE
    yia_utils ${YIA_SDL3}
    ${YIA_AVFORMAT} ${YIA_AVCODEC} ${YIA_SWRESAMPLE} ${YIA_SWSCALE} ${YIA_AVUTIL}
    ${YIA_PLATFORM_LIBS})

add_library(yia_render STATIC
    ${CMAKE_CURRENT_SOURCE_DIR}/render/render_gpu.c
    ${CMAKE_CURRENT_SOURCE_DIR}/render/render_text.c)
yia_module(yia_render)
target_link_libraries(yia_render PRIVATE
    yia_utils ${YIA_SDL3} ${YIA_SDL3_TTF} ${YIA_FREETYPE}
    ${YIA_PLATFORM_LIBS})

add_library(yia_app STATIC
    ${CMAKE_CURRENT_SOURCE_DIR}/app/app.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/plugins.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/window_frame.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/theme.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/track_meta.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/media_keys.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/app_state.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/single_instance.c
    ${CMAKE_CURRENT_SOURCE_DIR}/app/crash_handler.c
)
yia_module(yia_app)
target_link_libraries(yia_app PRIVATE
    yia_utils yia_config yia_audio yia_render
    ${YIA_SDL3} ${YIA_SDL3_TTF}
    ${YIA_AVFORMAT} ${YIA_AVCODEC} ${YIA_SWRESAMPLE} ${YIA_SWSCALE} ${YIA_AVUTIL}
    ${YIA_FREETYPE} ${YIA_PLATFORM_LIBS})

# ------------------------------------------------------------
# Facade: only the public entry point is compiled into yiacore itself.
# Logger/memory exports come from yia_utils with YIA_LOGGER_BUILD.
# ------------------------------------------------------------
add_library(yiacore SHARED
    ${CMAKE_CURRENT_SOURCE_DIR}/app/core_entry.c)
target_include_directories(yiacore PRIVATE
    "${PROJECT_SOURCE_DIR}/src"
    "${PROJECT_SOURCE_DIR}/sdk"
    "${YIA_GEN_INCLUDE}")
target_compile_definitions(yiacore PRIVATE YIA_LOGGER_BUILD)
set_target_properties(yiacore PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    C_VISIBILITY_PRESET hidden)
add_dependencies(yiacore gen_shaders)
target_link_libraries(yiacore PRIVATE
    yia_app yia_utils yia_config yia_audio yia_render
    ${YIA_SDL3} ${YIA_SDL3_TTF} ${YIA_FREETYPE}
    ${YIA_AVFORMAT} ${YIA_AVCODEC} ${YIA_SWRESAMPLE} ${YIA_SWSCALE} ${YIA_AVUTIL}
    ${YIA_PLATFORM_LIBS})

# Thin launcher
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

set(YIA_PLUGIN_OUTPUT_DIR "$<TARGET_FILE_DIR:yiamusic>/plugins")

# Windows runtime DLL deployment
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

# Built-in UI plugin
add_library(builtin_ui SHARED
    ${CMAKE_CURRENT_SOURCE_DIR}/plugins/builtin_ui.c
    ${CMAKE_CURRENT_SOURCE_DIR}/plugins/ui_theme.c
    ${CMAKE_CURRENT_SOURCE_DIR}/plugins/ui_backdrop.c
    ${CMAKE_CURRENT_SOURCE_DIR}/plugins/ui_draw.c
    ${CMAKE_CURRENT_SOURCE_DIR}/plugins/ui_panels.c
    ${CMAKE_CURRENT_SOURCE_DIR}/plugins/ui_settings.c
    ${CMAKE_CURRENT_SOURCE_DIR}/plugins/ui_layout.c)
target_include_directories(builtin_ui PRIVATE
    "${PROJECT_SOURCE_DIR}/sdk" "${PROJECT_SOURCE_DIR}/src")
if(NOT WIN32)
    set_target_properties(builtin_ui PROPERTIES PREFIX "")
endif()
set_target_properties(builtin_ui PROPERTIES OUTPUT_NAME "builtin_ui")

add_custom_command(TARGET builtin_ui POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${YIA_PLUGIN_OUTPUT_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:builtin_ui>" "${YIA_PLUGIN_OUTPUT_DIR}")

# Keep VS multi-config output at build/<preset>/<Config> (not src/<Config>),
# so packaging and the launcher agree on one runtime directory.
set_target_properties(yiamusic yiacore builtin_ui PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")


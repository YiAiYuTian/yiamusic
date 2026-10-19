# Install rules: runtime / dev components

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
install(FILES ${PROJECT_SOURCE_DIR}/README.md ${PROJECT_SOURCE_DIR}/yiamusic.ini ${PROJECT_SOURCE_DIR}/LICENSE
    DESTINATION "${YIA_RUNTIME_DIR}"
    COMPONENT runtime)
install(FILES ${PROJECT_SOURCE_DIR}/docs/MUSIC_README.txt
    DESTINATION "${YIA_RUNTIME_DIR}/music"
    RENAME README.txt
    COMPONENT runtime)
if(UNIX)
    install(FILES ${PROJECT_SOURCE_DIR}/licenses/LINUX-THIRD-PARTY.txt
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
install(FILES ${PROJECT_SOURCE_DIR}/yiamusic.ini ${PROJECT_SOURCE_DIR}/README.md ${PROJECT_SOURCE_DIR}/LICENSE
    DESTINATION "${YIA_DEV_PREFIX}/bin" COMPONENT dev)
install(FILES ${PROJECT_SOURCE_DIR}/sdk/yia_plugin.h ${PROJECT_SOURCE_DIR}/sdk/yia_ui.h
    DESTINATION "${YIA_DEV_PREFIX}/include/sdk" COMPONENT dev)
install(FILES ${PROJECT_SOURCE_DIR}/docs/PLUGIN_DEVELOPMENT.md
    DESTINATION "${YIA_DEV_PREFIX}/docs" COMPONENT dev)
install(FILES ${PROJECT_SOURCE_DIR}/examples/hello_plugin.c
              ${PROJECT_SOURCE_DIR}/examples/plugin-dev/CMakeLists.txt
              ${PROJECT_SOURCE_DIR}/examples/plugin-dev/ui_demo.c
    DESTINATION "${YIA_DEV_PREFIX}/sample" COMPONENT dev)

install(EXPORT yiacoreTargets
    FILE yiacoreTargets.cmake
    NAMESPACE yia::
    DESTINATION "${YIA_DEV_PREFIX}/lib/cmake/yiacore"
    COMPONENT dev)
configure_package_config_file(
    ${PROJECT_SOURCE_DIR}/cmake/yiacoreConfig.cmake.in
    "${PROJECT_BINARY_DIR}/yiacoreConfig.cmake"
    INSTALL_DESTINATION "${YIA_DEV_PREFIX}/lib/cmake/yiacore")
write_basic_package_version_file(
    "${PROJECT_BINARY_DIR}/yiacoreConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    "${PROJECT_BINARY_DIR}/yiacoreConfig.cmake"
    "${PROJECT_BINARY_DIR}/yiacoreConfigVersion.cmake"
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
    install(FILES ${PROJECT_SOURCE_DIR}/licenses/LINUX-THIRD-PARTY.txt
        DESTINATION "${YIA_DEV_PREFIX}/bin/licenses" COMPONENT dev)
endif()


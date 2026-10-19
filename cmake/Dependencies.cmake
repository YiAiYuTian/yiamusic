# Dependencies: vcpkg import targets (Windows) / pkg-config (Linux)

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


# Shader generation: DXBC (Windows) / SPIR-V (Linux)


# ============================================================
# 着色器：Windows 生成 DXBC；Linux 用 glslangValidator 生成 SPIR-V
# 两个头文件导出相同接口（yia_dxbc_entry / yia_dxbc_lookup）
# ============================================================
set(YIA_SHADER_DIR "${PROJECT_SOURCE_DIR}/src/shaders")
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
                -P "${PROJECT_SOURCE_DIR}/cmake/GenSpirv.cmake"
        DEPENDS ${YIA_SHADER_SRCS} "${PROJECT_SOURCE_DIR}/cmake/GenSpirv.cmake"
        COMMENT "编译 HLSL -> SPIR-V -> gen/include/shaders_spirv.h")
    add_custom_target(gen_shaders_spirv DEPENDS "${YIA_GEN_INCLUDE}/shaders_spirv.h")
    add_dependencies(gen_shaders gen_shaders_spirv)
endif()

# ============================================================
# 核心库


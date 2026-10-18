# 生成 SPIR-V 着色器头（Linux / SDL_GPU Vulkan）
#
# 用法：
#   cmake -DGLSLANG=<glslangValidator> -DSHADER_DIR=<assets/shaders> \
#         -DOUT=<shaders_spirv.h> -P cmake/GenSpirv.cmake
#
# 产物与 Windows 的 shaders_dxbc.h 接口一致（yia_dxbc_entry / yia_dxbc_lookup），
# 这样 render_gpu.c 只需按平台切换 include 与 SDL_GPU_SHADERFORMAT_*。

if(NOT GLSLANG OR NOT SHADER_DIR OR NOT OUT)
    message(FATAL_ERROR "GenSpirv.cmake: 需要 -DGLSLANG= -DSHADER_DIR= -DOUT=")
endif()

file(GLOB shader_sources "${SHADER_DIR}/*.hlsl")
if(NOT shader_sources)
    message(FATAL_ERROR "GenSpirv.cmake: ${SHADER_DIR} 下没有 .hlsl")
endif()

set(decls "")
set(metas "")
get_filename_component(out_dir "${OUT}" DIRECTORY)
file(MAKE_DIRECTORY "${out_dir}")

foreach(path ${shader_sources})
    get_filename_component(name "${path}" NAME)          # color.vert.hlsl
    string(REGEX REPLACE "\\.hlsl$" "" stem "${name}")  # color.vert
    string(REPLACE "." "_" ident "${stem}")

    set(stage "")
    if(name MATCHES "\\.vert\\.hlsl$")
        set(stage vert)
    elseif(name MATCHES "\\.frag\\.hlsl$")
        set(stage frag)
    else()
        message(FATAL_ERROR "GenSpirv.cmake: 无法从 ${name} 判断着色器阶段（只支持 .vert/.frag）")
    endif()

    set(tmp "${out_dir}/${ident}.spv")
    execute_process(
        COMMAND "${GLSLANG}" -D -V --target-env vulkan1.1 -S ${stage} -e main -o "${tmp}" "${path}"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "glslangValidator 编译 ${name} 失败:\n${stdout}\n${stderr}")
    endif()

    file(READ "${tmp}" hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    file(REMOVE "${tmp}")

    string(APPEND decls "static const unsigned char k_spv_${ident}[] = {\n    ${bytes}\n};\n\n")
    string(APPEND metas "static const yia_dxbc_entry k_spv_${ident}_meta =\n    { \"${name}\", k_spv_${ident}, (unsigned int)sizeof(k_spv_${ident}) };\n\n")
endforeach()

file(WRITE "${OUT}"
"/* 由 cmake/GenSpirv.cmake 生成，勿手改。 */
#ifndef YIA_SHADERS_SPIRV_H
#define YIA_SHADERS_SPIRV_H

typedef struct yia_dxbc_entry
{
    const char* name;
    const unsigned char* data;
    unsigned int size;
} yia_dxbc_entry;

${decls}${metas}
static const yia_dxbc_entry* k_dxbc_entries[] = {
")
foreach(path ${shader_sources})
    get_filename_component(name "${path}" NAME)
    string(REGEX REPLACE "\\.hlsl$" "" stem "${name}")
    string(REPLACE "." "_" ident "${stem}")
    file(APPEND "${OUT}" "    &k_spv_${ident}_meta,\n")
endforeach()
file(APPEND "${OUT}"
"};

static const yia_dxbc_entry* yia_dxbc_lookup(const char* filename)
{
    size_t n = sizeof(k_dxbc_entries) / sizeof(k_dxbc_entries[0]);
    for (size_t i = 0; i < n; i++)
    {
        if (SDL_strcmp(k_dxbc_entries[i]->name, filename) == 0)
        {
            return k_dxbc_entries[i];
        }
    }
    return NULL;
}

#endif /* YIA_SHADERS_SPIRV_H */
")

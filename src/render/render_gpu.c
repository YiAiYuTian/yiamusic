#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L   /* mkstemp / fdopen */
#endif

#include "render/render_gpu.h"
#include "utils/std.h"
#include "utils/logger.h"
#include "utils/memory.h"

#include <math.h>
#include <string.h>

#ifdef _WIN32
#include <d3dcompiler.h>
/* 嵌入着色器（构建时由 assets/shaders/*.hlsl 生成，发布包无需携带 shaders/ 目录） */
#include "shaders_dxbc.h"
#define YIA_GPU_SHADER_FORMAT SDL_GPU_SHADERFORMAT_DXBC
#else
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
/* Linux：构建期 glslangValidator 生成的 SPIR-V（接口与 DXBC 表一致） */
#include "shaders_spirv.h"
#define YIA_GPU_SHADER_FORMAT SDL_GPU_SHADERFORMAT_SPIRV

/* Linux 插件自定义着色器依赖系统 glslangValidator（构建期不是必需） */
static int yia_glslang_available(void)
{
    static int cached = -1;
    if (cached < 0)
    {
        cached = (system("glslangValidator --version >/dev/null 2>&1") == 0) ? 1 : 0;
    }
    return cached;
}
#endif

/* ============================================================
 * 顶点布局
 *   颜色图元: float3 position(xy 像素, z 图层) + float4 color   = 7 floats
 *   文字图元: 上述 + float2 uv                                 = 9 floats
 * ============================================================ */
#define COLOR_VERTEX_FLOATS 7
#define TEXT_VERTEX_FLOATS 10

#define YIA_PI 3.14159265358979323846

struct render_context_s
{
    SDL_Window* window;
    SDL_GPUDevice* device;

    SDL_GPUGraphicsPipeline* pipeline_background;
    SDL_GPUGraphicsPipeline* pipeline_color;
    SDL_GPUGraphicsPipeline* pipeline_text;
    SDL_GPUSampler* sampler_linear;

    SDL_GPUBuffer* color_buffer;
    SDL_GPUBuffer* text_buffer;
    SDL_GPUTransferBuffer* color_transfer;
    SDL_GPUTransferBuffer* text_transfer;
    SDL_GPUGraphicsPipeline* pipeline_image;
    SDL_GPUBuffer* image_buffer;
    SDL_GPUTransferBuffer* image_transfer;
    SDL_GPUTexture* frame_texture;
    float frame_texture_quads[4 * 6 * 4];
    float frame_texture_alphas[4];
    float frame_texture_corner[4];   /* 圆角半径（像素，0 = 直角） */
    float frame_texture_rectw[4];    /* 目标矩形宽（圆角 SDF 用） */
    float frame_texture_recth[4];    /* 目标矩形高 */
    int frame_texture_quad_count;
    int background_enabled;
    float background_rgb[3];        /* 主背景清屏色（render_gpu_set_background_color） */
    float background_top[3];        /* 星空渐变上端（主题 BG_TOP） */
    float background_bottom[3];     /* 星空渐变下端 + 地平线微光（主题 BG_BOTTOM） */
    float star_density;             /* 星点密度 0..1 */
    float star_twinkle;             /* 闪烁强度 0..1 */
    float star_speed;               /* 漂移速度 0..3 */
    float star_brightness;          /* 亮度 0..2（0 = 关闭星空） */
    float star_meteor;              /* 流星强度 0..1 */
    float star_nebula;              /* 星云强度 0..1 */
    float background_scale;         /* 背景渐变亮度：深色 0.55 / 浅色 1.0 */

    /* 插件纹理批次（任意纹理，独立缓冲；每帧最多 64 个四边形） */
    SDL_GPUBuffer* plugin_buffer;
    SDL_GPUTransferBuffer* plugin_transfer;
    struct plugin_tex_item_s
    {
        SDL_GPUTexture* tex;
        float x, y, w, h, alpha;
    } plugin_items[64];
    int plugin_item_count;

    /* 插件 Shader 注册表（8 槽；内置顶点 + 插件片元） */
    SDL_GPUGraphicsPipeline* plugin_pipelines[8];
    SDL_GPUBuffer* shader_buffer;
    SDL_GPUTransferBuffer* shader_transfer;
    struct plugin_shader_quad_s
    {
        int pipeline_id;
        float x, y, w, h;
    } shader_quads[64];
    int shader_quad_count;
    float* color_map;
    float* text_map;

    int color_vertex_count;
    int text_vertex_count;

    SDL_GPUTexture* text_atlas;

    SDL_GPUCommandBuffer* cmd;
    SDL_GPUTexture* swapchain_texture;
    SDL_GPUTexture* depth_texture;
    Uint32 depth_width;
    Uint32 depth_height;
    SDL_GPUTextureFormat swapchain_format_saved;
    Uint32 width;
    Uint32 height;
    int frame_active;
    int frame_skipped;


    double time_seconds;
    float glow;
    float layer_z;            /* 当前 UI 层 0..1，越大越靠前 */
    float ui_alpha;           /* 节点整体透明度 */
    float ui_dx, ui_dy;       /* 节点整体偏移（像素） */
    float ui_scale;           /* 节点整体缩放，围绕窗口中心 */

    /* 批次溢出统计（本帧丢弃的顶点数，end_frame 限流告警后清零） */
    Uint64 color_drop_vertices;
    Uint64 text_drop_vertices;
    double last_drop_log_time;
};

/* ---------- HLSL -> DXBC 运行时编译 ---------- */

/* 从内存 HLSL 源编译并创建着色器（嵌入着色器与插件自定义管线共用） */
/* 片元统一缓冲布局（与插件约定一致，勿改字段顺序）：
   cbuffer YIA_UB : register(b0, space3) {
       float4 u_rect;        float4 u_resolution;   float4 u_time_energy;
   }; */
struct plugin_shader_uniforms_s
{
    float u_rect[4];
    float u_resolution[4];
    float u_time_energy[4];
};

static SDL_GPUShader* compile_hlsl_string(SDL_GPUDevice* device,
                                          const char* source,
                                          const char* debug_name,
                                          const char* target,
                                          SDL_GPUShaderStage stage,
                                          Uint32 num_samplers,
                                          Uint32 num_uniform_buffers)
{
#ifdef _WIN32
    ID3DBlob* code_blob = NULL;
    ID3DBlob* error_blob = NULL;

    HRESULT result = D3DCompile(source,
                                yia_strlen(source),
                                debug_name,
                                NULL,
                                NULL,
                                "main",
                                target,
                                D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
                                0,
                                &code_blob,
                                &error_blob);

    if (FAILED(result) || code_blob == NULL)
    {
        if (error_blob != NULL)
        {
            LOG_ERROR("render_gpu: 编译 %s 失败:%s",

                    debug_name, (const char*)error_blob->lpVtbl->GetBufferPointer(error_blob));
            error_blob->lpVtbl->Release(error_blob);
        }
        else
        {
            LOG_ERROR("render_gpu: 编译 %s 失败（HRESULT 0x%08lX）", debug_name, (unsigned long)result);

        }
        return NULL;
    }
    if (error_blob != NULL)
    {
        error_blob->lpVtbl->Release(error_blob);
    }

    SDL_GPUShaderCreateInfo shader_info;
    YIA_ZERO(shader_info);
    shader_info.code = (const Uint8*)code_blob->lpVtbl->GetBufferPointer(code_blob);
    shader_info.code_size = (Uint32)code_blob->lpVtbl->GetBufferSize(code_blob);
    shader_info.entrypoint = "main";
    shader_info.format = YIA_GPU_SHADER_FORMAT;
    shader_info.stage = stage;
    shader_info.num_samplers = num_samplers;
    shader_info.num_storage_textures = 0;
    shader_info.num_storage_buffers = 0;
    shader_info.num_uniform_buffers = num_uniform_buffers;

    SDL_GPUShader* shader = SDL_CreateGPUShader(device, &shader_info);
    code_blob->lpVtbl->Release(code_blob);

    if (shader == NULL)
    {
        LOG_ERROR("render_gpu: 创建着色器 %s 失败: %s", debug_name, SDL_GetError());

    }
    return shader;
#else
    /* Linux：运行时用外部 glslangValidator 把插件提供的 HLSL 编译为 SPIR-V。
       核心内置着色器仍在构建期生成，不依赖此路径。 */
    (void)target;
    if (!yia_glslang_available())
    {
        static int warned;
        if (!warned)
        {
            warned = 1;
            LOG_WARN("render_gpu: 未找到 glslangValidator，插件自定义着色器不可用"
                     "（安装 glslang-tools 后重启即可）");
        }
        return NULL;
    }
    const char* glsl_stage = (stage == SDL_GPU_SHADERSTAGE_VERTEX) ? "vert" : "frag";
    char hlsl_path[] = "/tmp/yia_plugin_XXXXXX";
    int fd = mkstemp(hlsl_path);
    if (fd < 0)
    {
        LOG_ERROR("render_gpu: 创建临时文件失败（%s）", debug_name);
        return NULL;
    }
    FILE* fp = fdopen(fd, "wb");
    if (fp == NULL)
    {
        close(fd);
        unlink(hlsl_path);
        return NULL;
    }
    fwrite(source, 1, yia_strlen(source), fp);
    fclose(fp);

    char spv_path[64];
    yia_snprintf(spv_path, sizeof(spv_path), "%s.spv", hlsl_path);
    char command[512];
    yia_snprintf(command, sizeof(command),
                 "glslangValidator -D -V --target-env vulkan1.1 -S %s -e main -o %s %s >/dev/null 2>&1",
                 glsl_stage, spv_path, hlsl_path);
    int rc = system(command);
    unlink(hlsl_path);
    if (rc != 0)
    {
        unlink(spv_path);
        LOG_ERROR("render_gpu: 运行时编译 %s 失败（需要 glslangValidator）", debug_name);
        return NULL;
    }

    size_t spv_size = 0;
    Uint8* spv = (Uint8*)yia_load_file(spv_path, &spv_size);
    unlink(spv_path);
    if (spv == NULL || spv_size == 0)
    {
        LOG_ERROR("render_gpu: 读取 %s 的 SPIR-V 失败", debug_name);
        yia_free_platform(spv);
        return NULL;
    }

    SDL_GPUShaderCreateInfo shader_info;
    YIA_ZERO(shader_info);
    shader_info.code = spv;
    shader_info.code_size = (Uint32)spv_size;
    shader_info.entrypoint = "main";
    shader_info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    shader_info.stage = stage;
    shader_info.num_samplers = num_samplers;
    shader_info.num_uniform_buffers = num_uniform_buffers;
    SDL_GPUShader* shader = SDL_CreateGPUShader(device, &shader_info);
    yia_free_platform(spv);
    if (shader == NULL)
    {
        LOG_ERROR("render_gpu: 创建着色器 %s 失败: %s", debug_name, SDL_GetError());
    }
    return shader;
#endif
}

/* 内置着色器：构建期已由 tools/shader_compile.c 预编译为 DXBC 并嵌入，直接上传 */
static SDL_GPUShader* create_shader_from_dxbc(SDL_GPUDevice* device,
                                              const char* filename,
                                              SDL_GPUShaderStage stage,
                                              Uint32 num_samplers,
                                              Uint32 num_uniform_buffers)
{
    const yia_dxbc_entry* entry = yia_dxbc_lookup(filename);
    if (entry == NULL)
    {
        LOG_ERROR("render_gpu: 预编译着色器表中找不到 %s（请重新 configure 生成 shaders_dxbc.h）", filename);

        return NULL;
    }

    SDL_GPUShaderCreateInfo shader_info;
    YIA_ZERO(shader_info);
    shader_info.code = entry->data;
    shader_info.code_size = entry->size;
    shader_info.entrypoint = "main";
    shader_info.format = YIA_GPU_SHADER_FORMAT;
    shader_info.stage = stage;
    shader_info.num_samplers = num_samplers;
    shader_info.num_storage_textures = 0;
    shader_info.num_storage_buffers = 0;
    shader_info.num_uniform_buffers = num_uniform_buffers;

    SDL_GPUShader* shader = SDL_CreateGPUShader(device, &shader_info);
    if (shader == NULL)
    {
        LOG_ERROR("render_gpu: 创建着色器 %s 失败: %s", filename, SDL_GetError());

    }
    return shader;
}

/* ---------- 图形管线创建 ---------- */

static SDL_GPUGraphicsPipeline* create_pipeline(SDL_GPUDevice* device,
                                                SDL_GPUShader* vertex_shader,
                                                SDL_GPUShader* fragment_shader,
                                                SDL_GPUTextureFormat swapchain_format,
                                                const SDL_GPUVertexAttribute* attributes,
                                                Uint32 attribute_count,
                                                Uint32 vertex_pitch,
                                                int enable_blend,
                                                int depth_test)
{
    SDL_GPUGraphicsPipelineCreateInfo pipeline_info;
    YIA_ZERO(pipeline_info);

    /* 这些描述结构的地址会被 createinfo 引用，必须与调用同作用域存活 */
    SDL_GPUVertexBufferDescription buffer_description;
    YIA_ZERO(buffer_description);
    SDL_GPUColorTargetDescription color_target;
    YIA_ZERO(color_target);

    pipeline_info.vertex_shader = vertex_shader;
    pipeline_info.fragment_shader = fragment_shader;
    pipeline_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;

    if (attributes != NULL)
    {
        buffer_description.slot = 0;
        buffer_description.pitch = vertex_pitch;
        buffer_description.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
        buffer_description.instance_step_rate = 0;

        pipeline_info.vertex_input_state.vertex_buffer_descriptions = &buffer_description;
        pipeline_info.vertex_input_state.num_vertex_buffers = 1;
        pipeline_info.vertex_input_state.vertex_attributes = attributes;
        pipeline_info.vertex_input_state.num_vertex_attributes = attribute_count;
    }

    SDL_GPURasterizerState rasterizer;
    YIA_ZERO(rasterizer);
    rasterizer.fill_mode = SDL_GPU_FILLMODE_FILL;
    rasterizer.cull_mode = SDL_GPU_CULLMODE_NONE;
    rasterizer.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    rasterizer.enable_depth_clip = true;
    pipeline_info.rasterizer_state = rasterizer;

    SDL_GPUMultisampleState multisample;
    YIA_ZERO(multisample);
    multisample.sample_count = SDL_GPU_SAMPLECOUNT_1;
    multisample.sample_mask = 0;
    pipeline_info.multisample_state = multisample;

    SDL_GPUDepthStencilState depth_stencil;
    YIA_ZERO(depth_stencil);
    depth_stencil.enable_depth_test = depth_test ? true : false;
    depth_stencil.enable_depth_write = depth_test ? true : false;
    depth_stencil.compare_op = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
    pipeline_info.depth_stencil_state = depth_stencil;

    color_target.format = swapchain_format;
    if (enable_blend)
    {
        SDL_GPUColorTargetBlendState* blend = &color_target.blend_state;
        blend->src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        blend->dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        blend->color_blend_op = SDL_GPU_BLENDOP_ADD;
        blend->src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        blend->dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        blend->alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        blend->enable_blend = true;
    }

    pipeline_info.target_info.color_target_descriptions = &color_target;
    pipeline_info.target_info.num_color_targets = 1;
    pipeline_info.target_info.has_depth_stencil_target = true;
    pipeline_info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;

    return SDL_CreateGPUGraphicsPipeline(device, &pipeline_info);
}


/* 背景管线片元 Uniform（HLSL 中 2 x float4 打包） */
struct background_uniforms_s
{
    float color_top[3];
    float glow;
    float color_bottom[3];
    float time;
    float params[4];   /* x=星点密度 y=闪烁 z=漂移速度 w=亮度 */
    float params2[4];  /* x=流星 y=星云 z/w 预留 */
};

/* 顶点变换 Uniform（resolution + padding = 16 字节） */
struct transform_uniforms_s
{
    float resolution[2];
    float padding[2];
};

/* ---------- 生命周期 ---------- */

struct render_context_s* render_gpu_create(SDL_Window* window)
{
    struct render_context_s* context = (struct render_context_s*)yia_calloc(1, sizeof(struct render_context_s));
    if (context == NULL)
    {
        return NULL;
    }
    context->window = window;

    SDL_GPUDevice* device = SDL_CreateGPUDevice(YIA_GPU_SHADER_FORMAT, true, NULL);
    if (device == NULL)
    {
        LOG_ERROR("render_gpu: 创建 GPU 设备失败: %s", SDL_GetError());

        yia_free(context);
        return NULL;
    }
    context->device = device;

    if (!SDL_ClaimWindowForGPUDevice(device, window))
    {
        LOG_ERROR("render_gpu: 绑定窗口失败: %s", SDL_GetError());

        render_gpu_destroy(context);
        return NULL;
    }

    if (!SDL_SetGPUSwapchainParameters(device, window,
                                       SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
                                       SDL_GPU_PRESENTMODE_VSYNC))
    {
        LOG_ERROR("render_gpu: 设置交换链参数失败: %s", SDL_GetError());

    }

    context->swapchain_format_saved = SDL_GetGPUSwapchainTextureFormat(device, window);

    /* ---- 着色器 ---- */
    SDL_GPUShader* fullscreen_vs = create_shader_from_dxbc(device, "fullscreen.vert.hlsl",
                                                            SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    SDL_GPUShader* background_fs = create_shader_from_dxbc(device, "background.frag.hlsl",
                                                            SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 1);
    SDL_GPUShader* color_vs = create_shader_from_dxbc(device, "color.vert.hlsl",
                                                       SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader* color_fs = create_shader_from_dxbc(device, "color.frag.hlsl",
                                                       SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    SDL_GPUShader* text_vs = create_shader_from_dxbc(device, "text.vert.hlsl",
                                                      SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader* text_fs = create_shader_from_dxbc(device, "text.frag.hlsl",
                                                      SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);

    if (fullscreen_vs == NULL || background_fs == NULL || color_vs == NULL ||
        color_fs == NULL || text_vs == NULL || text_fs == NULL)
    {
        LOG_ERROR("render_gpu: 着色器编译失败，无法继续");

        render_gpu_destroy(context);
        return NULL;
    }

    /* ---- 管线 ---- */
    context->pipeline_background = create_pipeline(device, fullscreen_vs, background_fs,
                                                   context->swapchain_format_saved, NULL, 0, 0, 0, 0);

    SDL_GPUVertexAttribute color_attributes[2];
    YIA_ZERO(color_attributes);
    color_attributes[0].location = 0;
    color_attributes[0].buffer_slot = 0;
    color_attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    color_attributes[0].offset = 0;
    color_attributes[1].location = 1;
    color_attributes[1].buffer_slot = 0;
    color_attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    color_attributes[1].offset = 12;
    context->pipeline_color = create_pipeline(device, color_vs, color_fs,
                                              context->swapchain_format_saved,
                                              color_attributes, 2, COLOR_VERTEX_FLOATS * sizeof(float), 1, 1);

    SDL_GPUVertexAttribute text_attributes[3];
    YIA_ZERO(text_attributes);
    text_attributes[0].location = 0;
    text_attributes[0].buffer_slot = 0;
    text_attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    text_attributes[0].offset = 0;
    text_attributes[1].location = 1;
    text_attributes[1].buffer_slot = 0;
    text_attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    text_attributes[1].offset = 12;
    text_attributes[2].location = 2;
    text_attributes[2].buffer_slot = 0;
    text_attributes[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;  /* uv.xy + 图集层索引 */
    text_attributes[2].offset = 28;
    context->pipeline_text = create_pipeline(device, text_vs, text_fs,
                                             context->swapchain_format_saved,
                                             text_attributes, 3, TEXT_VERTEX_FLOATS * sizeof(float), 1, 1);

    /* ---- 图片管线（封面纹理四边形：两个 float2 顶点属性：位置 + UV） ---- */
    SDL_GPUShader* image_vs = create_shader_from_dxbc(device, "image.vert.hlsl",
                                                      SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader* image_fs = create_shader_from_dxbc(device, "image.frag.hlsl",
                                                      SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    if (image_vs != NULL && image_fs != NULL)
    {
        SDL_GPUVertexAttribute image_attributes[2];
        YIA_ZERO(image_attributes);
        image_attributes[0].location = 0;
        image_attributes[0].buffer_slot = 0;
        image_attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
        image_attributes[0].offset = 0;
        image_attributes[1].location = 1;
        image_attributes[1].buffer_slot = 0;
        image_attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
        image_attributes[1].offset = 8;
        context->pipeline_image = create_pipeline(device, image_vs, image_fs,
                                                  context->swapchain_format_saved,
                                                  image_attributes, 2, 4 * sizeof(float), 1, 0);   /* 图片/封面：不做深度测试，避免 z=0 被 UI 深度挡住 */
    }
    SDL_ReleaseGPUShader(device, image_vs);
    SDL_ReleaseGPUShader(device, image_fs);

    SDL_GPUBufferCreateInfo image_buffer_info;
    YIA_ZERO(image_buffer_info);
    image_buffer_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    image_buffer_info.size = 4 * 6 * 4 * sizeof(float);
    context->image_buffer = SDL_CreateGPUBuffer(device, &image_buffer_info);

    SDL_GPUTransferBufferCreateInfo image_transfer_info;
    YIA_ZERO(image_transfer_info);
    image_transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    image_transfer_info.size = 4 * 6 * 4 * sizeof(float);
    context->image_transfer = SDL_CreateGPUTransferBuffer(device, &image_transfer_info);

    context->frame_texture_quad_count = 0;
    context->frame_texture = NULL;
    context->frame_texture = NULL;
    context->background_enabled = 1;
    context->background_rgb[0] = 0.016f;
    context->background_rgb[1] = 0.018f;
    context->background_rgb[2] = 0.028f;

    /* 背景渐变默认值 = 暖色主题；宿主启动/切主题时用 set_background_colors 覆盖 */
    context->background_top[0] = 0.010f;
    context->background_top[1] = 0.010f;
    context->background_top[2] = 0.014f;
    context->background_bottom[0] = 0.048f;
    context->background_bottom[1] = 0.036f;
    context->background_bottom[2] = 0.026f;

    /* 星空默认参数：与旧版观感一致（约 20% 格子有星、半强度闪烁、原速） */
    context->star_density = 0.2f;
    context->star_twinkle = 0.85f;
    context->star_speed = 1.0f;
    context->star_brightness = 1.0f;
    context->star_meteor = 0.35f;
    context->star_nebula = 0.25f;
    context->background_scale = 0.55f;
    context->layer_z = 0.0f;
    context->ui_alpha = 1.0f;
    context->ui_dx = 0.0f;
    context->ui_dy = 0.0f;
    context->ui_scale = 1.0f;

    SDL_GPUBufferCreateInfo plugin_buffer_info;
    YIA_ZERO(plugin_buffer_info);
    plugin_buffer_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    plugin_buffer_info.size = 64 * 6 * 4 * sizeof(float);   /* 64 quad * 6 顶点 * float4 */
    context->plugin_buffer = SDL_CreateGPUBuffer(device, &plugin_buffer_info);
    SDL_GPUTransferBufferCreateInfo plugin_transfer_info;
    YIA_ZERO(plugin_transfer_info);
    plugin_transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    plugin_transfer_info.size = 64 * 6 * 4 * sizeof(float);
    context->plugin_transfer = SDL_CreateGPUTransferBuffer(device, &plugin_transfer_info);
    context->plugin_item_count = 0;

    SDL_GPUBufferCreateInfo shader_buffer_info;
    YIA_ZERO(shader_buffer_info);
    shader_buffer_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    shader_buffer_info.size = 64 * 6 * 4 * sizeof(float);
    context->shader_buffer = SDL_CreateGPUBuffer(device, &shader_buffer_info);
    SDL_GPUTransferBufferCreateInfo shader_transfer_info;
    YIA_ZERO(shader_transfer_info);
    shader_transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    shader_transfer_info.size = 64 * 6 * 4 * sizeof(float);
    context->shader_transfer = SDL_CreateGPUTransferBuffer(device, &shader_transfer_info);
    context->shader_quad_count = 0;
    for (int i = 0; i < 8; i++)
    {
        context->plugin_pipelines[i] = NULL;
    }

    if (context->pipeline_image == NULL || context->image_buffer == NULL ||
        context->image_transfer == NULL || context->plugin_buffer == NULL ||
        context->plugin_transfer == NULL || context->shader_buffer == NULL ||
        context->shader_transfer == NULL)
    {
        LOG_ERROR("render_gpu: 图片管线创建失败: %s", SDL_GetError());
    }

    SDL_ReleaseGPUShader(device, fullscreen_vs);
    SDL_ReleaseGPUShader(device, background_fs);
    SDL_ReleaseGPUShader(device, color_vs);
    SDL_ReleaseGPUShader(device, color_fs);
    SDL_ReleaseGPUShader(device, text_vs);
    SDL_ReleaseGPUShader(device, text_fs);

    if (context->pipeline_background == NULL || context->pipeline_color == NULL || context->pipeline_text == NULL)
    {
        LOG_ERROR("render_gpu: 创建管线失败: %s", SDL_GetError());

        render_gpu_destroy(context);
        return NULL;
    }

    /* ---- 采样器 ---- */
    SDL_GPUSamplerCreateInfo sampler_info;
    YIA_ZERO(sampler_info);
    sampler_info.min_filter = SDL_GPU_FILTER_LINEAR;
    sampler_info.mag_filter = SDL_GPU_FILTER_LINEAR;
    sampler_info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    sampler_info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler_info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler_info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler_info.min_lod = 0.0f;
    sampler_info.max_lod = 1000.0f;
    context->sampler_linear = SDL_CreateGPUSampler(device, &sampler_info);
    if (context->sampler_linear == NULL)
    {
        LOG_ERROR("render_gpu: 创建采样器失败: %s", SDL_GetError());

        render_gpu_destroy(context);
        return NULL;
    }

    /* ---- 顶点缓冲与传输缓冲 ---- */
    SDL_GPUBufferCreateInfo buffer_info;
    YIA_ZERO(buffer_info);
    buffer_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    buffer_info.size = YIA_COLOR_BATCH_MAX_VERTICES * COLOR_VERTEX_FLOATS * sizeof(float);
    context->color_buffer = SDL_CreateGPUBuffer(device, &buffer_info);

    buffer_info.size = YIA_TEXT_BATCH_MAX_VERTICES * TEXT_VERTEX_FLOATS * sizeof(float);
    context->text_buffer = SDL_CreateGPUBuffer(device, &buffer_info);

    SDL_GPUTransferBufferCreateInfo transfer_info;
    YIA_ZERO(transfer_info);
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = YIA_COLOR_BATCH_MAX_VERTICES * COLOR_VERTEX_FLOATS * sizeof(float);
    context->color_transfer = SDL_CreateGPUTransferBuffer(device, &transfer_info);

    transfer_info.size = YIA_TEXT_BATCH_MAX_VERTICES * TEXT_VERTEX_FLOATS * sizeof(float);
    context->text_transfer = SDL_CreateGPUTransferBuffer(device, &transfer_info);

    if (context->color_buffer == NULL || context->text_buffer == NULL ||
        context->color_transfer == NULL || context->text_transfer == NULL)
    {
        LOG_ERROR("render_gpu: 创建缓冲区失败: %s", SDL_GetError());

        render_gpu_destroy(context);
        return NULL;
    }

    LOG_INFO("render_gpu: 初始化完成");

    return context;
}

void render_gpu_destroy(struct render_context_s* context)
{
    if (context == NULL)
    {
        return;
    }

    if (context->device != NULL)
    {
        SDL_WaitForGPUIdle(context->device);
        if (context->pipeline_background != NULL)
        {
            SDL_ReleaseGPUGraphicsPipeline(context->device, context->pipeline_background);
        }
        if (context->pipeline_color != NULL)
        {
            SDL_ReleaseGPUGraphicsPipeline(context->device, context->pipeline_color);
        }
        if (context->pipeline_text != NULL)
        {
            SDL_ReleaseGPUGraphicsPipeline(context->device, context->pipeline_text);
        }
        if (context->pipeline_image != NULL)
        {
            SDL_ReleaseGPUGraphicsPipeline(context->device, context->pipeline_image);
        }
        if (context->sampler_linear != NULL)
        {
            SDL_ReleaseGPUSampler(context->device, context->sampler_linear);
        }
        if (context->color_buffer != NULL)
        {
            SDL_ReleaseGPUBuffer(context->device, context->color_buffer);
        }
        if (context->text_buffer != NULL)
        {
            SDL_ReleaseGPUBuffer(context->device, context->text_buffer);
        }
        if (context->color_transfer != NULL)
        {
            SDL_ReleaseGPUTransferBuffer(context->device, context->color_transfer);
        }
        if (context->text_transfer != NULL)
        {
            SDL_ReleaseGPUTransferBuffer(context->device, context->text_transfer);
        }
        if (context->image_buffer != NULL)
        {
            SDL_ReleaseGPUBuffer(context->device, context->image_buffer);
        }
        if (context->image_transfer != NULL)
        {
            SDL_ReleaseGPUTransferBuffer(context->device, context->image_transfer);
        }
        if (context->plugin_buffer != NULL)
        {
            SDL_ReleaseGPUBuffer(context->device, context->plugin_buffer);
        }
        if (context->plugin_transfer != NULL)
        {
            SDL_ReleaseGPUTransferBuffer(context->device, context->plugin_transfer);
        }
        if (context->shader_buffer != NULL)
        {
            SDL_ReleaseGPUBuffer(context->device, context->shader_buffer);
        }
        if (context->shader_transfer != NULL)
        {
            SDL_ReleaseGPUTransferBuffer(context->device, context->shader_transfer);
        }
        for (int i = 0; i < 8; i++)
        {
            if (context->plugin_pipelines[i] != NULL)
            {
                SDL_ReleaseGPUGraphicsPipeline(context->device, context->plugin_pipelines[i]);
                context->plugin_pipelines[i] = NULL;
            }
        }
        if (context->depth_texture != NULL)
        {
            SDL_ReleaseGPUTexture(context->device, context->depth_texture);
            context->depth_texture = NULL;
        }
        if (context->window != NULL)
        {
            SDL_ReleaseWindowFromGPUDevice(context->device, context->window);
        }
        SDL_DestroyGPUDevice(context->device);
    }
    yia_free(context);
}

void render_gpu_set_text_atlas(struct render_context_s* context, SDL_GPUTexture* atlas)
{
    if (context != NULL)
    {
        context->text_atlas = atlas;
    }
}

void render_gpu_set_layer(struct render_context_s* context, float z)
{
    if (context != NULL)
    {
        context->layer_z = SDL_clamp(z, 0.0f, 1.0f);
    }
}

void render_gpu_set_ui_alpha(struct render_context_s* context, float alpha)
{
    if (context != NULL)
    {
        context->ui_alpha = SDL_clamp(alpha, 0.0f, 1.0f);
    }
}

void render_gpu_set_ui_offset(struct render_context_s* context, float dx, float dy)
{
    if (context != NULL)
    {
        context->ui_dx = dx;
        context->ui_dy = dy;
    }
}

void render_gpu_set_ui_scale(struct render_context_s* context, float scale)
{
    if (context != NULL)
    {
        context->ui_scale = SDL_clamp(scale, 0.1f, 4.0f);
    }
}

SDL_GPUDevice* render_gpu_get_device(struct render_context_s* context)
{
    return context != NULL ? context->device : NULL;
}

/* ---------- 帧流程 ---------- */

/* 深度缓冲：UI 顶点 z 写入深度，高 z 覆盖低 z；按窗口尺寸惰性重建 */
static int ensure_depth_target(struct render_context_s* context)
{
    if (context->depth_texture != NULL &&
        context->depth_width == context->width &&
        context->depth_height == context->height)
    {
        return 0;
    }

    if (context->depth_texture != NULL)
    {
        SDL_ReleaseGPUTexture(context->device, context->depth_texture);
        context->depth_texture = NULL;
    }
    if (context->width == 0 || context->height == 0)
    {
        return -1;
    }

    SDL_GPUTextureCreateInfo info;
    YIA_ZERO(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    info.width = context->width;
    info.height = context->height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    context->depth_texture = SDL_CreateGPUTexture(context->device, &info);
    if (context->depth_texture == NULL)
    {
        LOG_ERROR("render_gpu: 创建深度纹理失败: %s", SDL_GetError());
        return -1;
    }
    context->depth_width = context->width;
    context->depth_height = context->height;
    return 0;
}


int render_gpu_begin_frame(struct render_context_s* context, double time_seconds, float glow)
{
    if (context == NULL)
    {
        return -1;
    }

    context->time_seconds = time_seconds;
    context->glow = SDL_clamp(glow, 0.0f, 1.0f);
    context->color_vertex_count = 0;
    context->text_vertex_count = 0;
    context->frame_texture_quad_count = 0;
    context->frame_texture = NULL;
    context->plugin_item_count = 0;
    context->shader_quad_count = 0;

    context->cmd = SDL_AcquireGPUCommandBuffer(context->device);
    if (context->cmd == NULL)
    {
        LOG_ERROR("render_gpu: 获取命令缓冲失败: %s", SDL_GetError());

        context->frame_skipped = 1;
        context->frame_active = 1;
        return -1;
    }

    if (!SDL_WaitAndAcquireGPUSwapchainTexture(context->cmd, context->window,
                                               &context->swapchain_texture,
                                               &context->width, &context->height) ||
        context->swapchain_texture == NULL)
    {
        /* 窗口最小化等情况：跳过绘制但命令缓冲照常提交 */
        context->frame_skipped = 1;
        context->frame_active = 1;
        return -1;
    }

    context->frame_skipped = 0;
    context->frame_active = 1;
    if (ensure_depth_target(context) != 0)
    {
        context->frame_skipped = 1;
    }

    /* 顶点传输缓冲每帧复用：cycle=true 由 SDL 内部轮换后备内存，
       上一帧 GPU 尚未读完后立即 map 也不会失败（SDL 官方 GPU 示例的标准做法）；
       cycle=false 在 GPU 积压/掉帧时会返回 NULL，本帧所有 UI 顶点被丢弃只剩背景 -> 整帧闪烁 */
    context->color_map = (float*)SDL_MapGPUTransferBuffer(context->device, context->color_transfer, true);
    context->text_map = (float*)SDL_MapGPUTransferBuffer(context->device, context->text_transfer, true);
    if (context->color_map == NULL || context->text_map == NULL)
    {
        LOG_ERROR("render_gpu: 顶点传输缓冲映射失败: %s", SDL_GetError());
        context->frame_skipped = 1;
        context->frame_active = 1;
        return -1;
    }
    return 0;
}

void render_gpu_end_frame(struct render_context_s* context)
{
    if (context == NULL || !context->frame_active)
    {
        return;
    }
    context->frame_active = 0;

    if (context->frame_skipped || context->cmd == NULL)
    {
        if (context->cmd != NULL)
        {
            SDL_SubmitGPUCommandBuffer(context->cmd);
        }
        context->cmd = NULL;
        if (context->color_map != NULL)
        {
            SDL_UnmapGPUTransferBuffer(context->device, context->color_transfer);
        }
        if (context->text_map != NULL)
        {
            SDL_UnmapGPUTransferBuffer(context->device, context->text_transfer);
        }
        context->color_map = NULL;
        context->text_map = NULL;
        return;
    }

    /* 传输缓冲写完即解除映射 */
    SDL_UnmapGPUTransferBuffer(context->device, context->color_transfer);
    SDL_UnmapGPUTransferBuffer(context->device, context->text_transfer);
    context->color_map = NULL;
    context->text_map = NULL;

    /* ---- 拷贝通道：上传顶点数据 ---- */
    /* 批次溢出告警（每秒最多一次，避免刷屏） */
    if ((context->color_drop_vertices > 0 || context->text_drop_vertices > 0) &&
        context->time_seconds - context->last_drop_log_time >= 1.0)
    {
        LOG_WARN("render_gpu: 批次溢出丢弃 %llu 个颜色顶点 / %llu 个文字顶点"
                 "（上限 %d / %d），可降低频谱段数或增大 YIA_COLOR_BATCH_MAX_VERTICES",
                 (unsigned long long)context->color_drop_vertices,
                 (unsigned long long)context->text_drop_vertices,
                 YIA_COLOR_BATCH_MAX_VERTICES, YIA_TEXT_BATCH_MAX_VERTICES);
        context->last_drop_log_time = context->time_seconds;
        context->color_drop_vertices = 0;
        context->text_drop_vertices = 0;
    }

    if (context->color_vertex_count > 0 || context->text_vertex_count > 0 ||
        (context->frame_texture != NULL && context->frame_texture_quad_count > 0))
    {
        SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(context->cmd);

        if (context->color_vertex_count > 0)
        {
            SDL_GPUTransferBufferLocation source;
            source.transfer_buffer = context->color_transfer;
            source.offset = 0;
            SDL_GPUBufferRegion destination;
            destination.buffer = context->color_buffer;
            destination.offset = 0;
            destination.size = (Uint32)context->color_vertex_count * COLOR_VERTEX_FLOATS * sizeof(float);
            SDL_UploadToGPUBuffer(copy_pass, &source, &destination, false);
        }
        if (context->text_vertex_count > 0)
        {
            SDL_GPUTransferBufferLocation source;
            source.transfer_buffer = context->text_transfer;
            source.offset = 0;
            SDL_GPUBufferRegion destination;
            destination.buffer = context->text_buffer;
            destination.offset = 0;
            destination.size = (Uint32)context->text_vertex_count * TEXT_VERTEX_FLOATS * sizeof(float);
            SDL_UploadToGPUBuffer(copy_pass, &source, &destination, false);
        }
        if (context->frame_texture != NULL && context->frame_texture_quad_count > 0)
        {
            /* queue_texture 已写入最终顶点，直接整块拷贝（映射失败则跳过本帧上传） */
            void* mapped = SDL_MapGPUTransferBuffer(context->device, context->image_transfer, false);
            if (mapped != NULL)
            {
                yia_memcpy(mapped, context->frame_texture_quads,
                           (size_t)context->frame_texture_quad_count * 6 * 4 * sizeof(float));
                SDL_UnmapGPUTransferBuffer(context->device, context->image_transfer);

                SDL_GPUTransferBufferLocation src;
                src.transfer_buffer = context->image_transfer;
                src.offset = 0;
                SDL_GPUBufferRegion dst;
                dst.buffer = context->image_buffer;
                dst.offset = 0;
                dst.size = (Uint32)context->frame_texture_quad_count * 6 * 4 * sizeof(float);
                SDL_UploadToGPUBuffer(copy_pass, &src, &dst, false);
            }
        }
        if (context->plugin_item_count > 0)
        {
            void* mapped = SDL_MapGPUTransferBuffer(context->device, context->plugin_transfer, false);
            if (mapped != NULL)
            {
                float* out = (float*)mapped;
                for (int i = 0; i < context->plugin_item_count; i++)
                {
                    const struct plugin_tex_item_s* it = &context->plugin_items[i];
                    float x = it->x, y = it->y;
                    float x2 = x + it->w, y2 = y + it->h;
                    float* v = out + (size_t)i * 6 * 4;
                    v[0]=x;  v[1]=y;  v[2]=0; v[3]=0;
                    v[4]=x2; v[5]=y;  v[6]=1; v[7]=0;
                    v[8]=x2; v[9]=y2; v[10]=1; v[11]=1;
                    v[12]=x; v[13]=y; v[14]=0; v[15]=0;
                    v[16]=x2; v[17]=y2; v[18]=1; v[19]=1;
                    v[20]=x; v[21]=y2; v[22]=0; v[23]=1;
                }
                SDL_UnmapGPUTransferBuffer(context->device, context->plugin_transfer);
                SDL_GPUTransferBufferLocation src;
                src.transfer_buffer = context->plugin_transfer;
                src.offset = 0;
                SDL_GPUBufferRegion dst;
                dst.buffer = context->plugin_buffer;
                dst.offset = 0;
                dst.size = (Uint32)context->plugin_item_count * 6 * 4 * sizeof(float);
                SDL_UploadToGPUBuffer(copy_pass, &src, &dst, false);
            }
        }
        if (context->shader_quad_count > 0)
        {
            void* mapped = SDL_MapGPUTransferBuffer(context->device, context->shader_transfer, false);
            if (mapped != NULL)
            {
                float* out = (float*)mapped;
                for (int i = 0; i < context->shader_quad_count; i++)
                {
                    const struct plugin_shader_quad_s* q = &context->shader_quads[i];
                    float x = q->x, y = q->y;
                    float x2 = x + q->w, y2 = y + q->h;
                    float* v = out + (size_t)i * 6 * 4;
                    v[0]=x;  v[1]=y;  v[2]=0; v[3]=0;
                    v[4]=x2; v[5]=y;  v[6]=1; v[7]=0;
                    v[8]=x2; v[9]=y2; v[10]=1; v[11]=1;
                    v[12]=x; v[13]=y; v[14]=0; v[15]=0;
                    v[16]=x2; v[17]=y2; v[18]=1; v[19]=1;
                    v[20]=x; v[21]=y2; v[22]=0; v[23]=1;
                }
                SDL_UnmapGPUTransferBuffer(context->device, context->shader_transfer);
                SDL_GPUTransferBufferLocation src;
                src.transfer_buffer = context->shader_transfer;
                src.offset = 0;
                SDL_GPUBufferRegion dst;
                dst.buffer = context->shader_buffer;
                dst.offset = 0;
                dst.size = (Uint32)context->shader_quad_count * 6 * 4 * sizeof(float);
                SDL_UploadToGPUBuffer(copy_pass, &src, &dst, false);
            }
        }

        SDL_EndGPUCopyPass(copy_pass);
    }

    /* ---- 渲染通道 ---- */
    SDL_GPUColorTargetInfo target_info;
    YIA_ZERO(target_info);
    target_info.texture = context->swapchain_texture;
    target_info.clear_color.r = context->background_enabled ? context->background_rgb[0] : 0.0f;
    target_info.clear_color.g = context->background_enabled ? context->background_rgb[1] : 0.0f;
    target_info.clear_color.b = context->background_enabled ? context->background_rgb[2] : 0.0f;
    target_info.clear_color.a = 1.0f;
    target_info.load_op = SDL_GPU_LOADOP_CLEAR;
    target_info.store_op = SDL_GPU_STOREOP_STORE;

    SDL_GPUDepthStencilTargetInfo depth_info;
    YIA_ZERO(depth_info);
    depth_info.texture = context->depth_texture;
    depth_info.clear_depth = 0.0f;
    depth_info.load_op = SDL_GPU_LOADOP_CLEAR;
    depth_info.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth_info.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth_info.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;

    SDL_GPURenderPass* render_pass = SDL_BeginGPURenderPass(context->cmd, &target_info, 1, &depth_info);

    /* 1) 背景 */
    struct background_uniforms_s background_data;
    background_data.color_top[0] = context->background_top[0];
    background_data.color_top[1] = context->background_top[1];
    background_data.color_top[2] = context->background_top[2];
    background_data.glow = context->glow;
    background_data.color_bottom[0] = context->background_bottom[0];
    background_data.color_bottom[1] = context->background_bottom[1];
    background_data.color_bottom[2] = context->background_bottom[2];
    background_data.time = (float)context->time_seconds;
    background_data.params[0] = context->star_density;
    background_data.params[1] = context->star_twinkle;
    background_data.params[2] = context->star_speed;
    background_data.params[3] = context->star_brightness;
    background_data.params2[0] = context->star_meteor;
    background_data.params2[1] = context->star_nebula;
    background_data.params2[2] = context->background_scale;
    background_data.params2[3] = 0.0f;

    if (context->background_enabled)
    {
        SDL_BindGPUGraphicsPipeline(render_pass, context->pipeline_background);
        SDL_PushGPUFragmentUniformData(context->cmd, 0, &background_data, (Uint32)sizeof(background_data));
        SDL_DrawGPUPrimitives(render_pass, 3, 1, 0, 0);
    }

    struct transform_uniforms_s transform_data;
    transform_data.resolution[0] = (float)context->width;
    transform_data.resolution[1] = (float)context->height;
    transform_data.padding[0] = 0.0f;
    transform_data.padding[1] = 0.0f;

    /* 2) 颜色图元批次 */
    if (context->color_vertex_count > 0)
    {
        SDL_BindGPUGraphicsPipeline(render_pass, context->pipeline_color);
        SDL_PushGPUVertexUniformData(context->cmd, 0, &transform_data, (Uint32)sizeof(transform_data));

        SDL_GPUBufferBinding color_binding;
        color_binding.buffer = context->color_buffer;
        color_binding.offset = 0;
        SDL_BindGPUVertexBuffers(render_pass, 0, &color_binding, 1);
        SDL_DrawGPUPrimitives(render_pass, (Uint32)context->color_vertex_count, 1, 0, 0);
    }

    /* 3) 文字批次 */
    if (context->text_vertex_count > 0 && context->text_atlas != NULL)
    {
        SDL_BindGPUGraphicsPipeline(render_pass, context->pipeline_text);
        SDL_PushGPUVertexUniformData(context->cmd, 0, &transform_data, (Uint32)sizeof(transform_data));

        SDL_GPUTextureSamplerBinding texture_binding;
        texture_binding.texture = context->text_atlas;
        texture_binding.sampler = context->sampler_linear;
        SDL_BindGPUFragmentSamplers(render_pass, 0, &texture_binding, 1);

        SDL_GPUBufferBinding text_binding;
        text_binding.buffer = context->text_buffer;
        text_binding.offset = 0;
        SDL_BindGPUVertexBuffers(render_pass, 0, &text_binding, 1);
        SDL_DrawGPUPrimitives(render_pass, (Uint32)context->text_vertex_count, 1, 0, 0);
    }

    /* 图片批次（封面纹理）：每 quad 独立 alpha，按首顶点偏移逐张绘制 */
    if (context->frame_texture != NULL && context->frame_texture_quad_count > 0)
    {
        SDL_BindGPUGraphicsPipeline(render_pass, context->pipeline_image);
        SDL_GPUTextureSamplerBinding texture_binding;
        texture_binding.texture = context->frame_texture;
        texture_binding.sampler = context->sampler_linear;
        SDL_BindGPUFragmentSamplers(render_pass, 0, &texture_binding, 1);

        SDL_GPUBufferBinding image_binding;
        image_binding.buffer = context->image_buffer;
        image_binding.offset = 0;
        SDL_BindGPUVertexBuffers(render_pass, 0, &image_binding, 1);
        for (int q = 0; q < context->frame_texture_quad_count; q++)
        {
            float params[4] = { context->frame_texture_alphas[q],
                                context->frame_texture_corner[q],
                                context->frame_texture_rectw[q],
                                context->frame_texture_recth[q] };
            SDL_PushGPUFragmentUniformData(context->cmd, 0, params,
                                           (Uint32)sizeof(params));
            SDL_DrawGPUPrimitives(render_pass, 6, 1, (Uint32)(q * 6), 0);
        }
    }

    /* 插件纹理批次：同一纹理连续段合并为一次 draw（按顶点偏移分段） */
    if (context->plugin_item_count > 0)
    {
        SDL_BindGPUGraphicsPipeline(render_pass, context->pipeline_image);
        SDL_GPUBufferBinding plugin_binding;
        plugin_binding.buffer = context->plugin_buffer;
        plugin_binding.offset = 0;
        SDL_BindGPUVertexBuffers(render_pass, 0, &plugin_binding, 1);
        int seg_start = 0;
        SDL_GPUTexture* seg_tex = context->plugin_items[0].tex;
        for (int i = 0; i < context->plugin_item_count; i++)
        {
            int end_seg = (context->plugin_items[i].tex != seg_tex);
            if (end_seg || i == context->plugin_item_count - 1)
            {
                int last = end_seg ? i - 1 : i;
                if (last >= seg_start)
                {
                    SDL_GPUTextureSamplerBinding tb;
                    tb.texture = seg_tex;
                    tb.sampler = context->sampler_linear;
                    SDL_BindGPUFragmentSamplers(render_pass, 0, &tb, 1);
                    float params[4] = { context->plugin_items[seg_start].alpha, 0.0f, 0.0f, 0.0f };
                    SDL_PushGPUFragmentUniformData(context->cmd, 0, params, (Uint32)sizeof(params));
                    SDL_DrawGPUPrimitives(render_pass,
                                          (Uint32)((last - seg_start + 1) * 6), 1,
                                          (Uint32)(seg_start * 6), 0);
                }
                seg_start = i;
                seg_tex = context->plugin_items[i].tex;
            }
        }
    }

    /* 插件 Shader 批次：同一管线连续段合并为一次 draw */
    if (context->shader_quad_count > 0)
    {
        struct plugin_shader_uniforms_s uniforms;
        uniforms.u_resolution[0] = (float)context->width;
        uniforms.u_resolution[1] = (float)context->height;
        uniforms.u_resolution[2] = 0.0f;
        uniforms.u_resolution[3] = 0.0f;
        uniforms.u_time_energy[0] = (float)context->time_seconds;
        uniforms.u_time_energy[1] = context->glow;   /* 频谱能量 0..1 */
        uniforms.u_time_energy[2] = 0.0f;            /* 鼠标 x 由插件经 get_mouse_state 自取 */
        uniforms.u_time_energy[3] = 0.0f;

        float vs_uniform[2] = { (float)context->width, (float)context->height };
        SDL_GPUBufferBinding shader_binding;
        shader_binding.buffer = context->shader_buffer;
        shader_binding.offset = 0;
        SDL_BindGPUVertexBuffers(render_pass, 0, &shader_binding, 1);
        SDL_PushGPUVertexUniformData(context->cmd, 0, vs_uniform, (Uint32)sizeof(vs_uniform));

        int seg_start = 0;
        int seg_pipe = context->shader_quads[0].pipeline_id;
        for (int i = 0; i < context->shader_quad_count; i++)
        {
            int end_seg = (context->shader_quads[i].pipeline_id != seg_pipe);
            if (end_seg || i == context->shader_quad_count - 1)
            {
                int last = end_seg ? i - 1 : i;
                if (last >= seg_start)
                {
                    const struct plugin_shader_quad_s* q0 = &context->shader_quads[seg_start];
                    SDL_BindGPUGraphicsPipeline(render_pass, context->plugin_pipelines[seg_pipe]);
                    uniforms.u_rect[0] = q0->x;
                    uniforms.u_rect[1] = q0->y;
                    uniforms.u_rect[2] = q0->w;
                    uniforms.u_rect[3] = q0->h;
                    SDL_PushGPUFragmentUniformData(context->cmd, 0, &uniforms,
                                                   (Uint32)sizeof(uniforms));
                    SDL_DrawGPUPrimitives(render_pass,
                                          (Uint32)((last - seg_start + 1) * 6), 1,
                                          (Uint32)(seg_start * 6), 0);
                }
                seg_start = i;
                seg_pipe = context->shader_quads[i].pipeline_id;
            }
        }
    }

    SDL_EndGPURenderPass(render_pass);
    SDL_SubmitGPUCommandBuffer(context->cmd);
    context->cmd = NULL;
}

void render_gpu_set_background_color(struct render_context_s* context, const float rgb[3])
{
    if (context == NULL || rgb == NULL)
    {
        return;
    }
    context->background_rgb[0] = rgb[0];
    context->background_rgb[1] = rgb[1];
    context->background_rgb[2] = rgb[2];
}

void render_gpu_set_background_colors(struct render_context_s* context,
                                      const float top[3], const float bottom[3])
{
    if (context == NULL || top == NULL || bottom == NULL)
    {
        return;
    }
    for (int i = 0; i < 3; i++)
    {
        context->background_top[i] = top[i];
        context->background_bottom[i] = bottom[i];
    }
}

void render_gpu_set_starfield(struct render_context_s* context,
                              float density, float twinkle,
                              float speed, float brightness,
                              float meteor, float nebula){
    if (context == NULL)
    {
        return;
    }
    context->star_density = SDL_clamp(density, 0.0f, 1.0f);
    context->star_twinkle = SDL_clamp(twinkle, 0.0f, 1.0f);
    context->star_speed = SDL_clamp(speed, 0.0f, 3.0f);
    context->star_brightness = SDL_clamp(brightness, 0.0f, 2.0f);
    context->star_meteor = SDL_clamp(meteor, 0.0f, 1.0f);
    context->star_nebula = SDL_clamp(nebula, 0.0f, 1.0f);
}

void render_gpu_set_background_scale(struct render_context_s* context, float scale)
{
    if (context == NULL)
    {
        return;
    }
    context->background_scale = SDL_clamp(scale, 0.0f, 1.5f);
}

/* ---------- 顶点入队 ---------- */

static int color_batch_has_room(struct render_context_s* context, int vertices)
{
    if (!context->frame_active || context->frame_skipped || context->color_map == NULL)
    {
        return 0;   /* 本帧不可绘制（最小化/未激活）：非溢出，不统计 */
    }
    if (context->color_vertex_count + vertices <= YIA_COLOR_BATCH_MAX_VERTICES)
    {
        return 1;
    }
    context->color_drop_vertices += (Uint64)SDL_max(vertices, 0);
    return 0;
}

static int text_batch_has_room(struct render_context_s* context, int vertices)
{
    if (!context->frame_active || context->frame_skipped || context->text_map == NULL)
    {
        return 0;   /* 本帧不可绘制（最小化/未激活）：非溢出，不统计 */
    }
    if (context->text_vertex_count + vertices <= YIA_TEXT_BATCH_MAX_VERTICES)
    {
        return 1;
    }
    context->text_drop_vertices += (Uint64)SDL_max(vertices, 0);
    return 0;
}

static void push_color_vertex(struct render_context_s* context, float x, float y, SDL_FColor color)
{
    float* out = context->color_map + (size_t)context->color_vertex_count * COLOR_VERTEX_FLOATS;
    float cx = (float)context->width * 0.5f;
    float cy = (float)context->height * 0.5f;
    out[0] = cx + (x + context->ui_dx - cx) * context->ui_scale;
    out[1] = cy + (y + context->ui_dy - cy) * context->ui_scale;
    out[2] = context->layer_z;
    out[3] = color.r;
    out[4] = color.g;
    out[5] = color.b;
    out[6] = color.a * context->ui_alpha;
    context->color_vertex_count++;
}

static void push_text_vertex(struct render_context_s* context, float x, float y, SDL_FColor color,
                             float u, float v, float layer)
{
    float* out = context->text_map + (size_t)context->text_vertex_count * TEXT_VERTEX_FLOATS;
    float cx = (float)context->width * 0.5f;
    float cy = (float)context->height * 0.5f;
    out[0] = cx + (x + context->ui_dx - cx) * context->ui_scale;
    out[1] = cy + (y + context->ui_dy - cy) * context->ui_scale;
    out[2] = context->layer_z;
    out[3] = color.r;
    out[4] = color.g;
    out[5] = color.b;
    out[6] = color.a * context->ui_alpha;
    out[7] = u;
    out[8] = v;
    out[9] = layer;
    context->text_vertex_count++;
}

void render_gpu_draw_filled_triangle(struct render_context_s* context,
                                     float x1, float y1, float x2, float y2, float x3, float y3,
                                     SDL_FColor color)
{
    if (!color_batch_has_room(context, 3))
    {
        return;
    }
    push_color_vertex(context, x1, y1, color);
    push_color_vertex(context, x2, y2, color);
    push_color_vertex(context, x3, y3, color);
}

void render_gpu_draw_colored_triangle(struct render_context_s* context,
                                      float x1, float y1, SDL_FColor color1,
                                      float x2, float y2, SDL_FColor color2,
                                      float x3, float y3, SDL_FColor color3)
{
    if (!color_batch_has_room(context, 3))
    {
        return;
    }
    push_color_vertex(context, x1, y1, color1);
    push_color_vertex(context, x2, y2, color2);
    push_color_vertex(context, x3, y3, color3);
}

void render_gpu_draw_quad(struct render_context_s* context, float x, float y, float width, float height,
                          SDL_FColor color)
{
    if (!color_batch_has_room(context, 6) || width <= 0.0f || height <= 0.0f)
    {
        return;
    }
    float x2 = x + width;
    float y2 = y + height;

    push_color_vertex(context, x, y, color);
    push_color_vertex(context, x2, y, color);
    push_color_vertex(context, x2, y2, color);
    push_color_vertex(context, x, y, color);
    push_color_vertex(context, x2, y2, color);
    push_color_vertex(context, x, y2, color);
}

void render_gpu_draw_gradient_quad(struct render_context_s* context, float x, float y, float width, float height,
                                   SDL_FColor color_top, SDL_FColor color_bottom)
{
    if (!color_batch_has_room(context, 6) || width <= 0.0f || height <= 0.0f)
    {
        return;
    }
    float x2 = x + width;
    float y2 = y + height;

    push_color_vertex(context, x, y, color_top);
    push_color_vertex(context, x2, y, color_top);
    push_color_vertex(context, x2, y2, color_bottom);
    push_color_vertex(context, x, y, color_top);
    push_color_vertex(context, x2, y2, color_bottom);
    push_color_vertex(context, x, y2, color_bottom);
}

void render_gpu_draw_rect_outline(struct render_context_s* context, float x, float y, float width, float height,
                                  float thickness, SDL_FColor color)
{
    if (width <= 0.0f || height <= 0.0f)
    {
        return;
    }
    float t = SDL_min(thickness, SDL_min(width, height) * 0.5f);

    render_gpu_draw_quad(context, x, y, width, t, color);
    render_gpu_draw_quad(context, x, y + height - t, width, t, color);
    render_gpu_draw_quad(context, x, y + t, t, height - 2.0f * t, color);
    render_gpu_draw_quad(context, x + width - t, y + t, t, height - 2.0f * t, color);
}

/* 线段描边（四边形，沿法线加厚；端点近似平头） */
void render_gpu_draw_line(struct render_context_s* context,
                          float x1, float y1, float x2, float y2,
                          float thickness, SDL_FColor color)
{
    if (thickness <= 0.0f)
    {
        return;
    }
    float dx = x2 - x1;
    float dy = y2 - y1;
    float length = SDL_sqrtf(dx * dx + dy * dy);
    if (length < 0.001f)
    {
        return;
    }
    float nx = -dy / length * thickness * 0.5f;
    float ny = dx / length * thickness * 0.5f;

    push_color_vertex(context, x1 + nx, y1 + ny, color);
    push_color_vertex(context, x1 - nx, y1 - ny, color);
    push_color_vertex(context, x2 + nx, y2 + ny, color);
    push_color_vertex(context, x1 - nx, y1 - ny, color);
    push_color_vertex(context, x2 - nx, y2 - ny, color);
    push_color_vertex(context, x2 + nx, y2 + ny, color);
}

/* 圆角矩形描边：沿圆角矩形轮廓采样后逐段画线（无内外径相减的几何技巧） */
void render_gpu_draw_rounded_rect_outline(struct render_context_s* context,
                                          float x, float y, float width, float height,
                                          float radius, float thickness, SDL_FColor color)
{
    if (width <= 0.0f || height <= 0.0f || thickness <= 0.0f)
    {
        return;
    }
    float r = SDL_clamp(radius, 0.0f, SDL_min(width, height) * 0.5f);
    float t = SDL_min(thickness, SDL_min(width, height) * 0.5f);
    if (r < 1.0f)
    {
        render_gpu_draw_rect_outline(context, x, y, width, height, t, color);
        return;
    }

    enum { ARC_SEGMENTS = 6 };
    float points[4 * (ARC_SEGMENTS + 1) + 4][2];
    int count = 0;

    points[count][0] = x + r;
    points[count][1] = y;
    count++;

    points[count][0] = x + width - r;
    points[count][1] = y;
    count++;

    /* 右上角：-90° -> 0° */
    for (int i = 1; i <= ARC_SEGMENTS; i++)
    {
        float angle = -(float)YIA_PI * 0.5f + ((float)YIA_PI * 0.5f) * (float)i / (float)ARC_SEGMENTS;
        points[count][0] = x + width - r + SDL_cosf(angle) * r;
        points[count][1] = y + r + SDL_sinf(angle) * r;
        count++;
    }

    points[count][0] = x + width;
    points[count][1] = y + height - r;
    count++;

    /* 右下角：0° -> 90° */
    for (int i = 1; i <= ARC_SEGMENTS; i++)
    {
        float angle = ((float)YIA_PI * 0.5f) * (float)i / (float)ARC_SEGMENTS;
        points[count][0] = x + width - r + SDL_cosf(angle) * r;
        points[count][1] = y + height - r + SDL_sinf(angle) * r;
        count++;
    }

    points[count][0] = x + r;
    points[count][1] = y + height;
    count++;

    /* 左下角：90° -> 180° */
    for (int i = 1; i <= ARC_SEGMENTS; i++)
    {
        float angle = (float)YIA_PI * 0.5f + ((float)YIA_PI * 0.5f) * (float)i / (float)ARC_SEGMENTS;
        points[count][0] = x + r + SDL_cosf(angle) * r;
        points[count][1] = y + height - r + SDL_sinf(angle) * r;
        count++;
    }

    points[count][0] = x;
    points[count][1] = y + r;
    count++;

    /* 左上角：180° -> 270° */
    for (int i = 1; i <= ARC_SEGMENTS; i++)
    {
        float angle = (float)YIA_PI + ((float)YIA_PI * 0.5f) * (float)i / (float)ARC_SEGMENTS;
        points[count][0] = x + r + SDL_cosf(angle) * r;
        points[count][1] = y + r + SDL_sinf(angle) * r;
        count++;
    }

    for (int i = 0; i < count; i++)
    {
        int next = (i + 1) % count;
        render_gpu_draw_line(context, points[i][0], points[i][1],
                             points[next][0], points[next][1], t, color);
    }
}

/* 扇形弧段（圆心 + 圆弧），推入三角形 */
static void push_arc_fan(struct render_context_s* context, float center_x, float center_y, float radius,
                         float start_angle, float end_angle, int segments, SDL_FColor color)
{
    if (!color_batch_has_room(context, segments * 3))
    {
        return;
    }
    /* 上一段的终点角度就是下一段的起点。
     * 增量旋转迭代：cos(a+step) = c*cs - s*ss，sin(a+step) = c*ss + s*cs，
     * 每段 4 乘 2 加替代一次 cosf/sinf（旋转矩阵保模，段数 ≤48 时浮点漂移 < 1e-5） */
    float step = (end_angle - start_angle) / (float)segments;
    float cos_prev = SDL_cosf(start_angle);
    float sin_prev = SDL_sinf(start_angle);
    float cs = SDL_cosf(step);
    float ss = SDL_sinf(step);

    for (int i = 0; i < segments; i++)
    {
        float cos_next = cos_prev * cs - sin_prev * ss;
        float sin_next = cos_prev * ss + sin_prev * cs;

        push_color_vertex(context, center_x, center_y, color);
        push_color_vertex(context, center_x + cos_prev * radius, center_y + sin_prev * radius, color);
        push_color_vertex(context, center_x + cos_next * radius, center_y + sin_next * radius, color);

        cos_prev = cos_next;
        sin_prev = sin_next;
    }
}

void render_gpu_draw_circle(struct render_context_s* context, float center_x, float center_y, float radius,
                            SDL_FColor color)
{
    if (radius <= 0.0f)
    {
        return;
    }
    int segments = SDL_clamp((int)(radius * 0.9f), 10, 28);
    push_arc_fan(context, center_x, center_y, radius, 0.0f, (float)(2.0 * YIA_PI), segments, color);
}

void render_gpu_draw_rounded_rect(struct render_context_s* context, float x, float y, float width, float height,
                                  float radius, SDL_FColor color)
{
    if (width <= 0.0f || height <= 0.0f)
    {
        return;
    }
    float r = SDL_clamp(radius, 0.0f, SDL_min(width, height) * 0.5f);

    if (r < 1.0f)
    {
        render_gpu_draw_quad(context, x, y, width, height, color);
        return;
    }

    /* 主体 + 四条边 + 四个角扇形 */
    render_gpu_draw_quad(context, x + r, y, width - 2.0f * r, height, color);
    render_gpu_draw_quad(context, x, y + r, r, height - 2.0f * r, color);
    render_gpu_draw_quad(context, x + width - r, y + r, r, height - 2.0f * r, color);

    float quarter = (float)(0.5 * YIA_PI);
    push_arc_fan(context, x + r, y + r, r, (float)YIA_PI, 1.5f * (float)YIA_PI, 5, color);
    push_arc_fan(context, x + width - r, y + r, r, 1.5f * (float)YIA_PI, 2.0f * (float)YIA_PI, 5, color);
    push_arc_fan(context, x + r, y + height - r, r, 0.5f * (float)YIA_PI, (float)YIA_PI, 5, color);
    push_arc_fan(context, x + width - r, y + height - r, r, 0.0f, quarter, 5, color);
}

void render_gpu_draw_ring_arc(struct render_context_s* context, float center_x, float center_y,
                              float radius_inner, float radius_outer,
                              float start_angle_deg, float end_angle_deg,
                              SDL_FColor color)
{
    if (radius_outer <= radius_inner || end_angle_deg <= start_angle_deg)
    {
        return;
    }

    float mid_radius = (radius_inner + radius_outer) * 0.5f;
    float arc_degrees = end_angle_deg - start_angle_deg;
    int segments = SDL_clamp((int)(arc_degrees / 360.0f * mid_radius * 0.9f) + 2, 3, 48);

    if (!color_batch_has_room(context, segments * 6))
    {
        return;
    }

    float start_angle = start_angle_deg * (float)YIA_PI / 180.0f;
    float step = arc_degrees * (float)YIA_PI / 180.0f / (float)segments;

    float c0 = SDL_cosf(start_angle);
    float s0 = SDL_sinf(start_angle);
    /* 增量旋转迭代，段内不再逐段调 cosf/sinf */
    float cs = SDL_cosf(step);
    float ss = SDL_sinf(step);
    for (int i = 0; i < segments; i++)
    {
        float c1 = c0 * cs - s0 * ss;
        float s1 = c0 * ss + s0 * cs;

        float ix0 = center_x + c0 * radius_inner;
        float iy0 = center_y + s0 * radius_inner;
        float ox0 = center_x + c0 * radius_outer;
        float oy0 = center_y + s0 * radius_outer;
        float ix1 = center_x + c1 * radius_inner;
        float iy1 = center_y + s1 * radius_inner;
        float ox1 = center_x + c1 * radius_outer;
        float oy1 = center_y + s1 * radius_outer;

        push_color_vertex(context, ix0, iy0, color);
        push_color_vertex(context, ox0, oy0, color);
        push_color_vertex(context, ox1, oy1, color);
        push_color_vertex(context, ix0, iy0, color);
        push_color_vertex(context, ox1, oy1, color);
        push_color_vertex(context, ix1, iy1, color);

        c0 = c1;
        s0 = s1;
    }
}

void render_gpu_push_text_quad(struct render_context_s* context, float x, float y, float width, float height,
                               float u0, float v0, float u1, float v1, SDL_FColor color,
                               float layer)
{
    if (!text_batch_has_room(context, 6) || width <= 0.0f || height <= 0.0f)
    {
        return;
    }
    float x2 = x + width;
    float y2 = y + height;

    push_text_vertex(context, x, y, color, u0, v0, layer);
    push_text_vertex(context, x2, y, color, u1, v0, layer);
    push_text_vertex(context, x2, y2, color, u1, v1, layer);
    push_text_vertex(context, x, y, color, u0, v0, layer);
    push_text_vertex(context, x2, y2, color, u1, v1, layer);
    push_text_vertex(context, x, y2, color, u0, v1, layer);
}

void render_gpu_queue_plugin_texture(struct render_context_s* context, SDL_GPUTexture* texture,
                                     float x, float y, float w, float h, float alpha)
{
    if (context == NULL || texture == NULL || w <= 0.0f || h <= 0.0f)
    {
        return;
    }
    if (!context->frame_active || context->frame_skipped)
    {
        return;   /* 本帧不可绘制（最小化/未激活） */
    }
    if (context->plugin_item_count >= 64)
    {
        return;   /* 容量满：本帧丢弃（插件应减少每帧绘制量） */
    }
    struct plugin_tex_item_s* it = &context->plugin_items[context->plugin_item_count++];
    it->tex = texture;
    it->x = x;
    it->y = y;
    it->w = w;
    it->h = h;
    it->alpha = alpha;
}

/* ---------- 插件 Shader（v9） ---------- */

static const char* PLUGIN_VS =
    "struct VI { float4 pos : TEXCOORD0; };\n"
    "cbuffer VUB : register(b0, space1) { float2 u_resolution; };\n"
    "struct VO { float4 position : SV_Position; float2 uv : TEXCOORD0; };\n"
    "VO main(VI input)\n"
    "{\n"
    " VO o;\n"
    " float2 clip = input.pos.xy / u_resolution * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);\n"
    " o.position = float4(clip, 0.0f, 1.0f);\n"
    " o.uv = input.pos.zw;\n"
    " return o;\n"
    "}\n";

int render_gpu_create_plugin_shader(struct render_context_s* context, const char* fragment_hlsl)
{
    if (context == NULL || fragment_hlsl == NULL)
    {
        return -1;
    }
    int slot = -1;
    for (int i = 0; i < 8; i++)
    {
        if (context->plugin_pipelines[i] == NULL)
        {
            slot = i;
            break;
        }
    }
    if (slot < 0)
    {
        LOG_ERROR("render_gpu: 插件 Shader 槽位已满（8/8）");
        return -1;
    }

    SDL_GPUShader* vs = compile_hlsl_string(context->device, PLUGIN_VS, "plugin_vs",
                                            "vs_5_1", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader* fs = compile_hlsl_string(context->device, fragment_hlsl, "plugin_fs",
                                            "ps_5_1", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 1);
    if (vs == NULL || fs == NULL)
    {
        SDL_ReleaseGPUShader(context->device, vs);
        SDL_ReleaseGPUShader(context->device, fs);
        return -1;
    }
    SDL_GPUVertexAttribute attrs[2];
    YIA_ZERO(attrs);
    attrs[0].location = 0;
    attrs[0].buffer_slot = 0;
    attrs[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    attrs[0].offset = 0;
    attrs[1].location = 1;
    attrs[1].buffer_slot = 0;
    attrs[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    attrs[1].offset = 8;
    SDL_GPUGraphicsPipeline* pipeline = create_pipeline(
        context->device, vs, fs, context->swapchain_format_saved, attrs, 2,
        4 * sizeof(float), 1, 1);
    SDL_ReleaseGPUShader(context->device, vs);
    SDL_ReleaseGPUShader(context->device, fs);
    if (pipeline == NULL)
    {
        return -1;
    }
    context->plugin_pipelines[slot] = pipeline;
    LOG_INFO("render_gpu: 插件 Shader 管线创建成功 id=%d", slot);
    return slot;
}

void render_gpu_destroy_plugin_shader(struct render_context_s* context, int pipeline_id)
{
    if (context == NULL || pipeline_id < 0 || pipeline_id >= 8)
    {
        return;
    }
    if (context->plugin_pipelines[pipeline_id] != NULL)
    {
        SDL_ReleaseGPUGraphicsPipeline(context->device, context->plugin_pipelines[pipeline_id]);
        context->plugin_pipelines[pipeline_id] = NULL;
    }
}

void render_gpu_draw_plugin_shader(struct render_context_s* context, int pipeline_id,
                                   float x, float y, float w, float h)
{
    if (context == NULL || pipeline_id < 0 || pipeline_id >= 8 ||
        context->plugin_pipelines[pipeline_id] == NULL || w <= 0.0f || h <= 0.0f)
    {
        return;
    }
    if (!context->frame_active || context->frame_skipped)
    {
        return;
    }
    if (context->shader_quad_count >= 64)
    {
        return;
    }
    struct plugin_shader_quad_s* q = &context->shader_quads[context->shader_quad_count++];
    q->pipeline_id = pipeline_id;
    q->x = x;
    q->y = y;
    q->w = w;
    q->h = h;
}

int render_gpu_get_width(const struct render_context_s* context)
{
    return context != NULL ? (int)context->width : 0;
}

SDL_GPUTexture* render_gpu_create_color_texture(struct render_context_s* context,
                                                int width, int height,
                                                const unsigned char* rgba)
{
    if (context == NULL || rgba == NULL || width <= 0 || height <= 0)
    {
        return NULL;
    }

    SDL_GPUTextureCreateInfo texture_info;
    YIA_ZERO(texture_info);
    texture_info.type = SDL_GPU_TEXTURETYPE_2D;
    texture_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    texture_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture_info.width = (Uint32)width;
    texture_info.height = (Uint32)height;
    texture_info.layer_count_or_depth = 1;
    texture_info.num_levels = 1;
    texture_info.sample_count = SDL_GPU_SAMPLECOUNT_1;

    SDL_GPUTexture* texture = SDL_CreateGPUTexture(context->device, &texture_info);
    if (texture == NULL)
    {
        return NULL;
    }
    SDL_SetGPUTextureName(context->device, texture, "album_art");

    SDL_GPUTransferBufferCreateInfo transfer_info;
    YIA_ZERO(transfer_info);
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = (Uint32)width * height * 4;

    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(context->device, &transfer_info);
    if (transfer == NULL)
    {
        SDL_ReleaseGPUTexture(context->device, texture);
        return NULL;
    }

    void* mapped = SDL_MapGPUTransferBuffer(context->device, transfer, false);
    if (mapped == NULL)
    {
        SDL_ReleaseGPUTransferBuffer(context->device, transfer);
        SDL_ReleaseGPUTexture(context->device, texture);
        return NULL;
    }
    /* 行序拷贝（RGBA 输入无行距，直接整块拷） */
    yia_memcpy(mapped, rgba, (size_t)width * height * 4);
    SDL_UnmapGPUTransferBuffer(context->device, transfer);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(context->device);
    SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(cmd);

    SDL_GPUTextureTransferInfo source;
    YIA_ZERO(source);
    source.transfer_buffer = transfer;
    source.offset = 0;
    source.pixels_per_row = (Uint32)width;
    source.rows_per_layer = (Uint32)height;

    SDL_GPUTextureRegion destination;
    YIA_ZERO(destination);
    destination.texture = texture;
    destination.w = (Uint32)width;
    destination.h = (Uint32)height;
    destination.d = 1;
    SDL_UploadToGPUTexture(copy_pass, &source, &destination, false);
    SDL_EndGPUCopyPass(copy_pass);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_WaitForGPUIdle(context->device);
    SDL_ReleaseGPUTransferBuffer(context->device, transfer);

    return texture;
}

void render_gpu_destroy_texture(struct render_context_s* context, SDL_GPUTexture* texture)
{
    if (context != NULL && texture != NULL)
    {
        SDL_WaitForGPUIdle(context->device);
        SDL_ReleaseGPUTexture(context->device, texture);
    }
}

void render_gpu_queue_texture_uv(struct render_context_s* context, SDL_GPUTexture* texture,
                                 float x, float y, float w, float h,
                                 float u0, float v0, float u1, float v1,
                                 float corner_px, float alpha)
{
    if (context == NULL || texture == NULL || context->frame_texture_quad_count >= 4)
    {
        return;
    }
    if (context->frame_texture != NULL && context->frame_texture != texture)
    {
        return;   /* 每帧仅支持一张纹理 */
    }
    context->frame_texture = texture;

    int quad = context->frame_texture_quad_count++;
    float* v = context->frame_texture_quads + (size_t)quad * 6 * 4;
    float x2 = x + w, y2 = y + h;

    /* 三角1 */
    v[0]  = x;  v[1]  = y;  v[2]  = u0; v[3]  = v0;
    v[4]  = x2; v[5]  = y;  v[6]  = u1; v[7]  = v0;
    v[8]  = x2; v[9]  = y2; v[10] = u1; v[11] = v1;
    /* 三角2 */
    v[12] = x;  v[13] = y;  v[14] = u0; v[15] = v0;
    v[16] = x2; v[17] = y2; v[18] = u1; v[19] = v1;
    v[20] = x;  v[21] = y2; v[22] = u0; v[23] = v1;

    context->frame_texture_alphas[quad] = alpha;
    context->frame_texture_corner[quad] = corner_px;
    context->frame_texture_rectw[quad] = w;
    context->frame_texture_recth[quad] = h;
}

void render_gpu_queue_texture(struct render_context_s* context, SDL_GPUTexture* texture,
                              float x, float y, float w, float h, float alpha)
{
    render_gpu_queue_texture_uv(context, texture, x, y, w, h,
                                0.0f, 0.0f, 1.0f, 1.0f, 0.0f, alpha);
}

int render_gpu_get_height(const struct render_context_s* context)
{
    return context != NULL ? (int)context->height : 0;
}

void render_gpu_set_background_enabled(struct render_context_s* context, int enabled)
{
    if (context != NULL)
    {
        context->background_enabled = enabled;
    }
}

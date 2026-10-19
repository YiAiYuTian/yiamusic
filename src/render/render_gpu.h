#ifndef YIA_RENDER_GPU_H
#define YIA_RENDER_GPU_H

#include <SDL3/SDL.h>

/*
 * SDL3 GPU 渲染核心（D3D12 后端，DXBC SM5_1 着色器运行时编译）：
 * - 三条管线：背景全屏渐变 / 颜色图元 / 文字纹理
 * - 每帧收集 CPU 顶点 -> 传输缓冲上传 -> 单个渲染通道绘制
 * - 所有绘制原语使用像素坐标（窗口客户区），y 向下
 */

#define YIA_COLOR_BATCH_MAX_VERTICES 131072
#define YIA_TEXT_BATCH_MAX_VERTICES  16384

struct render_context_s;

/* 创建 GPU 设备并声明窗口，编译三条管线；失败返回 NULL */
struct render_context_s* render_gpu_create(SDL_Window* window);
void render_gpu_destroy(struct render_context_s* context);

/* 底层 GPU 设备（供 render_text 创建纹理使用） */
SDL_GPUDevice* render_gpu_get_device(struct render_context_s* context);

/*
 * 开始一帧：获取命令缓冲与交换链纹理，映射顶点传输缓冲。
 * 返回 0 表示本帧可以绘制（窗口最小化时返回 -1，绘制调用将被忽略）。
 * time_seconds 用于背景动画，glow 0..1 控制底部呼吸光。
 */
int render_gpu_begin_frame(struct render_context_s* context, double time_seconds, float glow);
void render_gpu_end_frame(struct render_context_s* context);

/* 文字纹理图集由 render_text 模块创建后挂接进来 */
void render_gpu_set_text_atlas(struct render_context_s* context, SDL_GPUTexture* atlas);

/* 当前 UI 层：0（最底）..1（最上）；颜色/文字顶点写入 z，深度测试保证高 z 覆盖低 z */
void render_gpu_set_layer(struct render_context_s* context, float z);
void render_gpu_set_ui_alpha(struct render_context_s* context, float alpha);
void render_gpu_set_ui_offset(struct render_context_s* context, float dx, float dy);
void render_gpu_set_ui_scale(struct render_context_s* context, float scale);

/* ---------- 绘制原语（begin_frame 与 end_frame 之间调用） ---------- */

void render_gpu_draw_filled_triangle(struct render_context_s* context,
                                     float x1, float y1, float x2, float y2, float x3, float y3,
                                     SDL_FColor color);

/* 三顶点各自带颜色的三角形（渐隐彗尾等效果） */
void render_gpu_draw_colored_triangle(struct render_context_s* context,
                                      float x1, float y1, SDL_FColor color1,
                                      float x2, float y2, SDL_FColor color2,
                                      float x3, float y3, SDL_FColor color3);

void render_gpu_draw_quad(struct render_context_s* context,
                          float x, float y, float width, float height,
                          SDL_FColor color);

/* 垂直渐变四边形（上色 -> 下色） */
void render_gpu_draw_gradient_quad(struct render_context_s* context,
                                   float x, float y, float width, float height,
                                   SDL_FColor color_top, SDL_FColor color_bottom);

/* 矩形描边（内描边，thickness 向内收缩） */
void render_gpu_draw_rect_outline(struct render_context_s* context,
                                  float x, float y, float width, float height,
                                  float thickness, SDL_FColor color);

/* 线段（thickness 像素宽，平头端点） */
void render_gpu_draw_line(struct render_context_s* context,
                          float x1, float y1, float x2, float y2,
                          float thickness, SDL_FColor color);

/* 圆角矩形描边（沿轮廓采样画线；radius 自动钳制） */
void render_gpu_draw_rounded_rect_outline(struct render_context_s* context,
                                          float x, float y, float width, float height,
                                          float radius, float thickness, SDL_FColor color);

/* 圆角矩形（填充） */
void render_gpu_draw_rounded_rect(struct render_context_s* context,
                                  float x, float y, float width, float height,
                                  float radius, SDL_FColor color);

/* 圆形（填充） */
void render_gpu_draw_circle(struct render_context_s* context,
                            float center_x, float center_y, float radius,
                            SDL_FColor color);

/* 圆环弧段（角度制，0 度指向 +x，顺时针为 y 向下坐标系正方向） */
void render_gpu_draw_ring_arc(struct render_context_s* context,
                              float center_x, float center_y,
                              float radius_inner, float radius_outer,
                              float start_angle_deg, float end_angle_deg,
                              SDL_FColor color);

/* 文字四边形（由 render_text 模块调用；uv 为图集坐标 0..1） */
void render_gpu_push_text_quad(struct render_context_s* context,
                               float x, float y, float width, float height,
                               float u0, float v0, float u1, float v1,
                               SDL_FColor color,
                               float layer);

int render_gpu_get_width(const struct render_context_s* context);
int render_gpu_get_height(const struct render_context_s* context);

/* ---------- 封面纹理 ---------- */

/* 用 RGBA 像素创建 GPU 纹理（一次性上传，内部 wait idle）；失败返回 NULL */
SDL_GPUTexture* render_gpu_create_color_texture(struct render_context_s* context,
                                                int width, int height,
                                                const unsigned char* rgba);
void render_gpu_destroy_texture(struct render_context_s* context, SDL_GPUTexture* texture);
/* 关闭内置背景（纯黑 clear）；开启则走渐变+星空管线 */
void render_gpu_set_background_enabled(struct render_context_s* context, int enabled);
/* 排队绘制一张纹理四边形（本帧有效；每帧仅支持一张纹理） */
/* UV 子区域 + 圆角绘制（corner_px <= 0 为直角；u/v 为纹理归一坐标） */
void render_gpu_queue_texture_uv(struct render_context_s* context, SDL_GPUTexture* texture,
                                 float x, float y, float w, float h,
                                 float u0, float v0, float u1, float v1,
                                 float corner_px, float alpha);
void render_gpu_queue_texture(struct render_context_s* context, SDL_GPUTexture* texture,
                              float x, float y, float w, float h, float alpha);

/* 设置主背景清屏色（RGB 0..1；默认深黑） */
void render_gpu_set_background_color(struct render_context_s* context, const float rgb[3]);

/* 设置星空背景渐变的上/下颜色（主题驱动；关闭内置背景时无效） */
void render_gpu_set_background_colors(struct render_context_s* context,
                                      const float top[3], const float bottom[3]);

/* 星空参数：density 0..1 / twinkle 0..1 / speed 0..3 / brightness 0..2（0 = 关闭）
   meteor / nebula：流星与星云强度 0..1 */
void render_gpu_set_starfield(struct render_context_s* context,
                              float density, float twinkle,
                              float speed, float brightness,
                              float meteor, float nebula);

/* 背景渐变亮度：深色主题 0.55（默认），浅色主题 1.0 */
void render_gpu_set_background_scale(struct render_context_s* context, float scale);

/* 插件纹理批次：任意纹理、每帧最多 64 个四边形（与封面单槽独立）；
   同一纹理连续绘制会合并为一次 draw。容量满时静默丢弃本帧。 */
void render_gpu_queue_plugin_texture(struct render_context_s* context, SDL_GPUTexture* texture,
                                     float x, float y, float w, float h, float alpha);

/* ---------- 插件 Shader（v9） ---------- */

/* 用插件片元 HLSL 创建自定义管线（顶点固定为宿主内置：像素坐标 + 局部 UV）。
   片元签名固定：float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target；
   统一缓冲固定（见头注释 YIA_UB 约定）。返回管线 id（0..7），失败 -1。 */
int render_gpu_create_plugin_shader(struct render_context_s* context, const char* fragment_hlsl);
void render_gpu_destroy_plugin_shader(struct render_context_s* context, int pipeline_id);
/* 排队绘制一个矩形区域（本帧有效；同一管线连续绘制合并为一次 draw） */
void render_gpu_draw_plugin_shader(struct render_context_s* context, int pipeline_id,
                                   float x, float y, float w, float h);

#endif /* YIA_RENDER_GPU_H */

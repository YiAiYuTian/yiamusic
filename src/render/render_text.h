#ifndef YIA_RENDER_TEXT_H
#define YIA_RENDER_TEXT_H

#include <SDL3/SDL.h>

/*
 * SDL3_ttf 文字渲染模块：
 * - 加载字体（支持任意 UTF-8 路径，内存流方式；回退链 TTF_AddFallbackFont）
 * - 字形按 (码点, 像素档位) 缓存进 R8 单通道多页图集（2D 纹理数组：
 *   静态 UI 页 + 动态页，动态页满时按 LRU 淘汰最旧整页）
 * - 绘制接口产出文字四边形（走 render_gpu 的文字批次）；
 *   行布局缓存：布局一次、动画仅 scale 变换，零重排
 */

struct render_context;
struct text_context;

/*
 * 创建文字上下文。font_path 为空或加载失败时按常用字体列表回退
 * （微软雅黑 -> 雅黑 Light -> Segoe UI -> Arial）。全部失败返回 NULL。
 */
struct text_context* render_text_create(SDL_GPUDevice* device, const char* font_path);

void render_text_destroy(struct text_context* context);

/* 纹理图集（挂接到 render_gpu 用于绑定） */
SDL_GPUTexture* render_text_get_atlas(struct text_context* context);

/* 测量字符串宽度（像素） */
float render_text_measure(struct text_context* context, const char* text, float size_px);

/*
 * 在 (x, y)（字符串左上角，y 为行顶）绘制 UTF-8 字符串，
 * 返回该行总宽度。字形位图懒加载并上传图集。
 */
float render_text_draw(struct text_context* context, struct render_context* gpu,
                       float x, float y, const char* text, float size_px, SDL_FColor color);

/* 超过 max_width 时截断并追加 "..." */
float render_text_draw_ellipsized(struct text_context* context, struct render_context* gpu,
                                  float x, float y, const char* text, float size_px,
                                  SDL_FColor color, float max_width);

/* 动态变体：字形进可淘汰图集页（滚动歌词等长变文字用，避免占用静态页） */
float render_text_measure_dynamic(struct text_context* context, const char* text, float size_px);
float render_text_draw_dynamic(struct text_context* context, struct render_context* gpu,
                               float x, float y, const char* text, float size_px, SDL_FColor color);
float render_text_draw_ellipsized_dynamic(struct text_context* context, struct render_context* gpu,
                                          float x, float y, const char* text, float size_px,
                                          SDL_FColor color, float max_width);

/*
 * 把本帧积压的新字形上传到图集。
 * 必须在绘制调用之后、render_gpu_end_frame 之前调用。
 */
void render_text_flush_pending(struct text_context* context);

/* ---------- 行布局缓存（Layout Cache）：布局一次，动画仅 scale 变换，零重排 ----------
   每行按基档字号栅格化字形并记录顶点，draw 时仅乘 scale 系数（QQ 音乐式
   scaleX/scaleY 方案），不再每帧解码/查表/测量/切换字号。 */
struct text_line_layout;

struct text_line_layout* render_text_line_layout_create(struct text_context* context,
                                                       struct render_context* gpu,
                                                       const char* text, float size_px, int dynamic);
/* max_width > 0 时按 ellipsized 截断（布局时一次二分，动画期间不测量） */
struct text_line_layout* render_text_line_layout_create_ellipsized(struct text_context* context,
                                                                  struct render_context* gpu,
                                                                  const char* text, float size_px,
                                                                  int dynamic, float max_width);
void render_text_line_layout_destroy(struct text_line_layout* layout);
float render_text_line_layout_width(const struct text_line_layout* layout);
/* scale = 目标字号 / 布局基档字号；x/y 为行左上角（顶点相对原点缩放后平移） */
void render_text_line_layout_draw(struct render_context* gpu, const struct text_line_layout* layout,
                                  float x, float y, float scale, SDL_FColor color);

#endif /* YIA_RENDER_TEXT_H */

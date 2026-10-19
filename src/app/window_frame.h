#ifndef YIA_WINDOW_FRAME_H
#define YIA_WINDOW_FRAME_H

#include <SDL3/SDL.h>

/*
 * 无边框窗口交互模块：
 * - 窗口拖拽：按住客户区任意空白处拖动（SDL_CaptureMouse + SDL_SetWindowPosition，
 *   不进入 Win32 模态移动循环，拖动期间渲染循环照常运行 —— 根治"拖动窗口动画冻结"）
 * - 八向缩放：窗口边缘/四角 6px 命中区，光标形状自动切换
 * - F11 全屏：SDL_SetWindowFullscreen 无边框覆盖显示器，全屏时禁用拖拽与缩放
 * - DWM 圆角与投影（Win10/11，失败则静默降级）
 */

struct app_context_s;

/* 初始化：设置 DWM 圆角/投影、缓存系统光标。在创建窗口后调用一次 */
void window_frame_init(struct app_context_s* app);

/*
 * 鼠标按下：先于 UI 处理。
 * 命中边缘缩放区时返回 1（事件已消费）。全屏状态下无效。
 */
int window_frame_handle_button_down(struct app_context_s* app, float x, float y);

/* UI 未消费单击时调用：以该点为抓手开始拖动窗口 */
void window_frame_start_drag(struct app_context_s* app, float x, float y);

/* 鼠标抬起：结束拖拽/缩放，释放鼠标捕获 */
void window_frame_handle_button_up(struct app_context_s* app);

/* 鼠标移动：应用拖拽/缩放并维护边缘光标。返回 1 表示正在拖拽/缩放 */
int window_frame_handle_motion(struct app_context_s* app, float x, float y);

/* 全屏 / 窗口切换 */
void window_frame_toggle_fullscreen(struct app_context_s* app);

#endif /* YIA_WINDOW_FRAME_H */

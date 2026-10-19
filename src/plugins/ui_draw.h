#ifndef YIA_UI_DRAW_H
#define YIA_UI_DRAW_H

/*
 * 内置界面的通用绘制原语（ui_draw）：
 * - ui_draw_card：浮层卡片（压暗底 + 极淡抬升 + 强调色描边）
 * - ui_panel_centered_y：在「顶部安全区 ~ 进度条上方」之间垂直居中
 *
 * 只依赖宿主 API 与布局令牌，不持有 UI 状态，便于其他插件模块复用。
 */

#include "yia_plugin.h"
#include "ui_layout.h"

void ui_draw_card(const yia_host_api_t* api, void* host,
                  float x, float y, float w, float h, float radius);

float ui_panel_centered_y(const ui_layout_t* layout, float panel_height);

/* 调试视图（环境变量 YIA_UI_DEBUG=1）：控件矩形与标签 */
int ui_debug_on(void);
void ui_debug_rect(const yia_host_api_t* api, void* host,
                   float x, float y, float w, float h, const char* label);

/* 取路径的 basename（兼容 / 与 \） */
void ui_path_file_name(const char* path, char* out, size_t cap);

#endif /* YIA_UI_DRAW_H */

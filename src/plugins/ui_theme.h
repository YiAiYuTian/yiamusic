#ifndef YIA_UI_THEME_H
#define YIA_UI_THEME_H

/*
 * 内置界面的主题令牌层（ui_theme）：
 * 绘制代码里不允许再出现颜色字面量，一切颜色都经这里从宿主主题槽取值。
 *
 * - ui_theme_color：取一个语义槽，乘上调用方透明度
 * - ui_theme_ramp ：在 ACCENT -> ACCENT_2 之间插值（频谱/彗星/环形/波形的渐变）
 * - ui_theme_copy_alpha：复制颜色并覆盖 alpha（保留 RGB）
 */

#include "yia_plugin.h"

/* 主题切换过渡：CONFIG_RELOAD 时开始，on_draw 每帧推进（约 280ms） */
void ui_theme_begin_transition(void);
void ui_theme_advance(float dt);

void ui_theme_color(const yia_host_api_t* api, void* host, int slot, float alpha, float out[4]);

void ui_theme_ramp(const yia_host_api_t* api, void* host, float t, float alpha, float out[4]);

void ui_theme_copy_alpha(float out[4], const float src[4], float alpha);

#endif /* YIA_UI_THEME_H */

#ifndef YIA_UI_SETTINGS_H
#define YIA_UI_SETTINGS_H

/*
 * 设置面板（ui_settings）：外观 / 播放 / 音频 / 星空 四页。
 * 只负责绘制与页内交互（页签、星空滑块），页签状态由调用方持有；
 * 快捷键（F3、←→、Esc）仍由 builtin_ui 的状态机处理。
 */

#include "yia_plugin.h"
#include "ui_layout.h"

int ui_lyrics_fx_current(void);
void ui_lyrics_fx_set(int fx);

void ui_settings_draw(void* host, const yia_host_api_t* api, const ui_layout_t* layout,
                      int* tab, const char* loop_label, double now);

#endif /* YIA_UI_SETTINGS_H */

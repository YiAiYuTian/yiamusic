#ifndef YIA_UI_PANELS_H
#define YIA_UI_PANELS_H

/*
 * 内置界面的独立面板（ui_panels）：
 * - 歌词面板（F8）：滚动阅读 + 选中行（时间跳转由调用方处理）
 * - 迷你模式帧（F9）：480×160 紧凑视图，交互结果通过 ui_mini_action_t 返回
 *
 * 只依赖宿主 API 与布局令牌，不持有全局 UI 状态。
 */

#include "yia_plugin.h"
#include "ui_layout.h"

typedef struct ui_mini_action_s
{
    int quit;          /* 点了关闭 */
    int restore;       /* 点了还原 / 标题 / Esc 由调用方处理 */
    int toggle_pause;  /* 点了封面 */
} ui_mini_action_t;

/* 歌词面板：open=0 时直接返回；sel 指针用于选择/滚动，可能被修改 */
void ui_panels_draw_lyrics(void* host, const yia_host_api_t* api,
                           const ui_layout_t* layout, int open, int* sel);

/* 迷你模式帧：结果写入 action（调用方负责执行） */
void ui_panels_draw_mini(void* host, const yia_host_api_t* api, ui_mini_action_t* action);

/* 快捷键帮助层：模态压暗 + 自适应行高（open=0 时直接返回） */
void ui_panels_draw_help(void* host, const yia_host_api_t* api,
                         const ui_layout_t* layout, int open);

/* 均衡器 / 收藏 / 音频信息卡 / 最近播放（可见性与互斥由调用方判断） */
void ui_panels_draw_eq(void* host, const yia_host_api_t* api,
                       const ui_layout_t* layout, int* sel, const char* preset_name);
void ui_panels_draw_favorites(void* host, const yia_host_api_t* api,
                              const ui_layout_t* layout, int* sel);
void ui_panels_draw_info(void* host, const yia_host_api_t* api, const ui_layout_t* layout);
void ui_panels_draw_history(void* host, const yia_host_api_t* api, const ui_layout_t* layout, int* sel);

#endif /* YIA_UI_PANELS_H */

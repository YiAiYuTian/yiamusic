#ifndef YIA_SETTINGS_H
#define YIA_SETTINGS_H

#include "config/config.h"

/*
 * 运行时设置（yiamusic.settings）：
 * 记录上次会话的主题/语言/音量/循环/视觉/桌面歌词/窗口位置尺寸，
 * 与手写的 yiamusic.ini 分离——ini 是"用户配置"，settings 是"程序状态"。
 *
 * 优先级：ini 中显式写出的键 > settings > 内置默认值。
 * 写入使用同目录临时文件 + 原子改名，失败只影响持久化，不影响运行。
 */

struct app_settings_s
{
    int has_theme;
    int theme;

    int has_lang;
    int lang;

    int has_volume;
    float volume;

    int has_loop_mode;
    int loop_mode;

    int has_visual_style;
    int visual_style;

    int has_desktop_lyrics;
    int desktop_lyrics;

    int has_window_pos;
    int window_x;
    int window_y;

    int has_window_size;
    int window_width;
    int window_height;
};

void settings_init(struct app_settings_s* settings);

/* 读取成功后把文件里的键标记为 has_*；文件不存在返回 -1（不是错误） */
int settings_load(struct app_settings_s* settings, const char* path);

/* 原子写入（path.tmp -> path）；返回 0 成功 */
int settings_save(const struct app_settings_s* settings, const char* path);

/* 把 settings 合并进 config：ini 已显式配置的键保持不动 */
void settings_apply(const struct app_settings_s* settings, struct app_config_s* config);

#endif /* YIA_SETTINGS_H */

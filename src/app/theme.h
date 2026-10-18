#ifndef YIA_THEME_H
#define YIA_THEME_H

#ifdef __cplusplus
extern "C" {
#endif

/* 主题（宿主全局；SDK 经 get_theme_color 暴露） */
enum
{
    YIA_THEME_WARM = 0,      /* 暖砂（默认，暖琥珀） */
    YIA_THEME_INK,           /* 水墨（浅色） */
    YIA_THEME_CELADON,       /* 青瓷（浅色） */
    YIA_THEME_DUSK,          /* 暮山（深色） */
    YIA_THEME_PLUM,          /* 梅影（浅色） */
    YIA_THEME_PAPER,         /* 纸白（浅色日间） */
    YIA_THEME_COUNT
};

/* 颜色槽位（get_theme_color 的 slot 参数）
 * 0..6 为 v11 已有槽位（旧插件按序读取，不可重排）；
 * 7..13 为扩展槽位（追加在尾部，旧插件不感知，新代码用语义名访问）。 */
enum
{
    YIA_COLOR_BG = 0,        /* 主背景（清屏色） */
    YIA_COLOR_PANEL,         /* 面板/轨道底衬 */
    YIA_COLOR_ACCENT,        /* 高亮：进度/频谱/选中 */
    YIA_COLOR_TEXT,          /* 主文字 */
    YIA_COLOR_DIM,           /* 次要文字/图标 */
    YIA_COLOR_DIVIDER,       /* 分割线 */
    YIA_COLOR_WARN,          /* 警告 */
    YIA_COLOR_BG_TOP,        /* 背景渐变上端（星空底） */
    YIA_COLOR_BG_BOTTOM,     /* 背景渐变下端（地平线微光） */
    YIA_COLOR_SCRIM,         /* 文字衬底/压暗遮罩（配 alpha 使用） */
    YIA_COLOR_SHADOW,        /* 投影/描边阴影（配 alpha 使用） */
    YIA_COLOR_ACCENT_2,      /* 次强调：频谱渐变另一端 */
    YIA_COLOR_ACCENT_SOFT,   /* 柔和强调：光晕/轨道/未选中 */
    YIA_COLOR_FOCUS,         /* 焦点/悬停高亮 */
    YIA_COLOR_COUNT
};

/* 语言（宿主全局；SDK 经 get_ui_text 暴露） */
enum
{
    YIA_LANG_ZH = 0,
    YIA_LANG_EN,
    YIA_LANG_COUNT
};

int theme_index(void);
void theme_set(int index);
int theme_cycle(void);
const char* theme_name(void);
/* 主题数量 / 指定索引名称（越界返回空串；v12 SDK 用） */
int theme_count(void);
const char* theme_name_at(int index);
/* 浅色主题（纸白）：宿主据此关闭星空、调整背景亮度与遮罩语义 */
int theme_is_light(int index);
int theme_current_is_light(void);
/* 当前主题第 slot 个颜色（RGB 0..1 + alpha，4 分量；静态存储勿修改） */
const float* theme_get_color(int slot);
/* 指定主题索引的槽位颜色（不切换当前主题），越界返回黑色 */
const float* theme_get_color_at(int index, int slot);

int theme_lang(void);
void theme_set_lang(int lang);
/* 内置文案表：未知 key 返回 key 本身 */
const char* theme_get_text(const char* key);

#ifdef __cplusplus
}
#endif

#endif /* YIA_THEME_H */

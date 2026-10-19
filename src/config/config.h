#ifndef YIA_CONFIG_H
#define YIA_CONFIG_H

/*
 * 运行时配置模块：窗口尺寸、频谱灵敏度、循环模式、字体大小等。
 * 支持从可执行文件同目录下的 yiamusic.ini 读取 "key = value" 覆盖默认值。
 */

#define YIA_CONFIG_INI_NAME       "yiamusic.ini"
#define YIA_CONFIG_FONT_PATH_MAX  512
#define YIA_CONFIG_MUSIC_DIR_MAX  512

enum app_loop_mode
{
    APP_LOOP_OFF = 0,     /* 不循环，播完停止 */
    APP_LOOP_ALL = 1,     /* 列表循环 */
    APP_LOOP_ONE = 2,     /* 单曲循环 */
    APP_LOOP_RANDOM = 3,  /* 随机播放 */
    APP_LOOP_MODE_COUNT = 4
};

enum app_visual_style
{
    APP_VISUAL_BARS = 0,        /* 经典频谱条 */
    APP_VISUAL_COMET = 1,       /* 彗星：圆头线尾，颜色循环 */
    APP_VISUAL_WAVEFORM = 2,    /* 时域波形 */
    APP_VISUAL_CIRCULAR = 3,    /* 环形频谱 */
    APP_VISUAL_STYLE_COUNT = 4
};

/* ini 中显式写出的键：这些键优先于 yiamusic.settings 的上次会话值 */
enum app_config_explicit
{
    CFG_EXPLICIT_THEME = 1u << 0,
    CFG_EXPLICIT_LANG = 1u << 1,
    CFG_EXPLICIT_VOLUME = 1u << 2,
    CFG_EXPLICIT_LOOP = 1u << 3,
    CFG_EXPLICIT_VISUAL = 1u << 4,
    CFG_EXPLICIT_DESKTOP_LYRICS = 1u << 5,
    CFG_EXPLICIT_WINDOW_SIZE = 1u << 6,
    CFG_EXPLICIT_WINDOW_POS = 1u << 7
};

struct app_config_s
{
    int window_width;
    int window_height;
    int window_x;                   /* -1 = 由窗口系统决定 */
    int window_y;
    int vsync_enabled;

    int fft_size;                   /* FFT 点数（2 的幂） */
    int spectrum_bar_count;         /* 频谱条数量 */
    float spectrum_sensitivity;     /* 灵敏度，越大越灵敏 */
    float spectrum_attack;          /* 上升平滑系数 */
    float spectrum_release;         /* 衰减平滑系数 */

    float default_volume;
    enum app_loop_mode loop_mode;
    enum app_visual_style visual_style;

    /* 星空氛围（背景着色器）：开关 + 密度/闪烁/漂移/亮度 */
    int stars_enabled;
    float stars_density;            /* 0..1 */
    float stars_twinkle;            /* 0..1 */
    float stars_speed;              /* 0..3 */
    float stars_brightness;         /* 0..2 */
    float stars_meteor;             /* 0..1，流星强度 */
    float stars_nebula;             /* 0..1，星云强度 */

    /* 桌面歌词样式 */
    float desktop_lyrics_size;      /* 20..48 */
    float desktop_lyrics_opacity;   /* 0.2..1.0 */

    /* 均衡器（10 段 peaking + preamp，dB；eq_gain 全 0 = 关闭） */
    int eq_enabled;
    float eq_gain[10];
    float eq_preamp;

    int font_size_title;
    int font_size_info;
    int font_size_toast;
    int font_size_list;

    int toast_lifetime_ms;
    int ui_idle_timeout_ms;
    int plugins_enabled;            /* 是否扫描 plugins/ 目录 */
    int builtin_ui;                 /* 内置界面（关=仅插件 on_draw 绘制界面） */
    int builtin_background;         /* 内置背景（关=纯黑 clear，插件 on_background 接管） */

    char font_path[YIA_CONFIG_FONT_PATH_MAX];
    char music_dir[YIA_CONFIG_MUSIC_DIR_MAX];

    int theme;                      /* YIA_THEME_*（warm=0 默认 / midnight） */
    int lang;                       /* YIA_LANG_*（zh=0 默认 / en） */
    int desktop_lyrics;             /* 桌面歌词（1=启动显示；默认 0，U 键切换） */

    unsigned int explicit_mask;     /* CFG_EXPLICIT_*：ini 里显式写出的键 */
};

void config_set_defaults(struct app_config_s* config);
int config_load_file(struct app_config_s* config, const char* path);

#endif /* YIA_CONFIG_H */

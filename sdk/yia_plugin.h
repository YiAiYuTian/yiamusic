#ifndef YIA_PLUGIN_H
#define YIA_PLUGIN_H

/*
 * yiamusic 插件 SDK（纯 C 接口，无任何依赖）
 * ============================================================
 * 最简入口示例（完整可编译插件，保存为 my_plugin.c 编译为 DLL 即可）：
 *
 *   #include "yia_plugin.h"
 *
 *   static const yia_host_api_t* api = NULL;
 *   static void* host = NULL;
 *
 *   static void* create(const yia_host_api_t* a, void* h, uint32_t sz)
 *   {
 *       api = a;  host = h;
 *       return (void*)1;              // 返回非 NULL 即加载成功
 *   }
 *
 *   static void on_draw(void* ud, void* h, float w, float h2, double t)
 *   {
 *       float c[4] = { 1, 1, 1, 1 };
 *       api->draw_text(h, 10, 10, "Hello", 16, c);
 *   }
 *
 *   YIA_PLUGIN_EXPORT const yia_plugin_desc_t* yia_plugin_query(uint32_t v)
 *   {
 *       static yia_plugin_desc_t d;
 *       d.api_version = YIA_PLUGIN_API_VERSION;
 *       d.name = "my_plugin";
 *       d.create = create;
 *       d.cbs.on_draw = on_draw;
 *       return &d;
 *   }
 *
 * 编译：cl /LD /utf-8 my_plugin.c /Fe:plugins/my_plugin.dll
 *
 * ============================================================
 * 加载规则：
 *   - 宿主启动时扫描 plugins/ 下的 dll，逐个校验加载
 *   - 版本协商：宿主从自身版本向下逐级调用 yia_plugin_query(v)，
 *     插件返回 NULL 表示不认该版本；某版返回 desc 且 api_version == v 即按该版加载。
 *     旧插件（只认自己编译时的版本）因此仍可在新宿主里按前缀兼容运行：
 *     宿主函数表只允许在尾部追加字段，旧插件读取的仍是同一前缀。
 *   - 缺符号 / 版本不兼容 / create 返回 NULL / 回调崩溃 → 仅禁用该 DLL 并记日志
 *   - plugins/plugins.list 可选白名单（每行一个 DLL 名，# 注释）
 *   - ini plugins = 0 关闭插件系统；builtin_ui = 0 跳过内置界面
 *   - ini builtin_background = 0 关闭内置背景（插件 on_background 接管）
 *
 * 约定：
 *   - 所有字符串均为 UTF-8
 *   - 回调运行在宿主主线程，必须尽快返回（禁止阻塞/弹窗/消息循环）
 *   - 绘制类函数只在 on_draw 回调内有效
 *   - 宿主返回的字符串归宿主所有，仅在本次回调内有效
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define YIA_PLUGIN_API_VERSION 20
#define YIA_PLUGIN_QUERY_SYMBOL "yia_plugin_query"

#if defined(_WIN32)
#define YIA_PLUGIN_EXPORT __declspec(dllexport)
#else
#define YIA_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

/* ---------- 日志级别（log_ex 用；与宿主 logger_level_t 一致） ---------- */
#define YIA_LOG_TRACE 0
#define YIA_LOG_DEBUG 1
#define YIA_LOG_INFO  2
#define YIA_LOG_WARN  3
#define YIA_LOG_ERROR 4
#define YIA_LOG_FATAL 5

/* ---------- 事件常量（on_event 的 event 参数） ---------- */
enum
{
    YIA_EVENT_STARTUP = 1,           /* data = NULL，全部模块就绪 */
    YIA_EVENT_SHUTDOWN = 2,          /* data = NULL，宿主退出前 */
    YIA_EVENT_TRACK_START = 3,       /* data = const yia_track_info_t* */
    YIA_EVENT_TRACK_END = 4,         /* data = const yia_track_info_t*，自然播完 */
    YIA_EVENT_STATE_CHANGED = 5,     /* data = const int*，YIA_STATE_* */
    YIA_EVENT_SEEK = 6,              /* data = const double*，目标秒 */
    YIA_EVENT_VOLUME = 7,            /* data = const float*，0..1 */
    YIA_EVENT_DROP = 8,              /* data = const yia_drop_info_t*，拖入文件 */
    YIA_EVENT_LYRICS_LINE = 9,       /* data = const int*，当前歌词行（-1 无） */
    YIA_EVENT_FAVORITE_CHANGED = 10, /* data = const int*（曲目索引） */
    YIA_EVENT_EQ_CHANGED = 11,       /* data = NULL，用 get_eq_gain 读取 */
    YIA_EVENT_SPEED_CHANGED = 12,    /* data = const float*（新倍速） */
    YIA_EVENT_CONFIG_RELOAD = 13,    /* data = NULL */
    YIA_EVENT_QUEUE_CHANGED = 14,    /* data = NULL，用 get_track_count 读取 */
    YIA_EVENT_HOTKEY = 15             /* data = const int*，插件注册的热键 cmd_id */
};

/* ---------- 播放状态 ---------- */
enum
{
    YIA_STATE_STOPPED = 0,
    YIA_STATE_PLAYING = 1,
    YIA_STATE_PAUSED = 2
};

/* ---------- 循环模式 ---------- */
enum
{
    YIA_LOOP_OFF = 0,     /* 不循环，播完停止 */
    YIA_LOOP_ALL = 1,     /* 列表循环 */
    YIA_LOOP_ONE = 2,     /* 单曲循环 */
    YIA_LOOP_RANDOM = 3   /* 随机播放 */
};

/* ---------- DSP 音频处理回调 ----------
 * 解码线程、EQ 之后、PCM 入环形队列之前调用。
 * frames 为交织 float 立体声（可原地修改），frame_count 为帧数。
 * 实时约束：禁止阻塞 / 分配 / 文件 IO / 弹窗——只做纯数学变换。
 * 注意：宿主为全局单槽——后注册的插件覆盖先前注册者，多插件请自行协作。 */
typedef void (*yia_dsp_fn)(void* userdata, float* frames, int frame_count);

/* ---------- 曲目信息 ---------- */
typedef struct yia_track_info_s
{
    const char* path;    /* 文件完整路径（UTF-8） */
    const char* title;   /* 标题（元数据缺失时回退文件名） */
    const char* artist;  /* 艺术家 */
    const char* album;   /* 专辑 */
    double duration;     /* 时长秒；0 = 未知 */
    int index;           /* 当前列表序号（0 起） */
    int count;           /* 列表曲目总数 */
} yia_track_info_t;

/* ---------- 拖放信息 ---------- */
typedef struct yia_drop_info_s
{
    const char* const* paths;  /* UTF-8 路径数组 */
    int count;                 /* 路径条数 */
} yia_drop_info_t;

/* ---------- 播放历史条目 ---------- */
typedef struct yia_play_entry_s
{
    const char* path;      /* 曲目路径（UTF-8，归宿主所有，仅本次调用有效） */
    double played_at;      /* 开始播放的单调秒 */
} yia_play_entry_t;

/* ---------- UI 度量（v12；1280×800 基准，已按窗口缩放） ----------
 * 插件用它与内置界面对齐（安全区/进度条/行高/字号），不必再自己猜比例。 */
typedef struct yia_ui_metrics_s
{
    float scale;             /* 当前缩放（0.85..1.8） */
    float width, height;     /* 窗口逻辑尺寸 */
    float safe_top;          /* 顶部安全区（内容起始） */
    float safe_bottom;       /* 底部安全区上沿（标题/进度之上） */
    float bar_x, bar_y, bar_w; /* 进度条几何 */
    float row_h;             /* 列表行高 */
    float title_size;        /* 曲目标题字号 */
    float info_size;         /* 次要信息字号 */
    float list_size;         /* 列表行字号 */
} yia_ui_metrics_t;

/* ============================================================
 * 宿主 API（函数指针表，版本化向前兼容）
 * ============================================================
 * 所有函数首参为宿主句柄（create 回调收到的 host 指针）。
 * 绘制类函数只在 on_draw 回调内有效。
 * 坐标为窗口客户区像素（y 向下），宿主按 1280×800 基准等比缩放。
 */
/* get_theme_color 颜色槽位
 * 0..6 为早期版本已有槽位（顺序固定，不可重排）；
 * 7..13 为追加槽位：旧插件可忽略，新插件用语义名访问。 */
enum
{
    YIA_THEME_COLOR_BG = 0,     /* 主背景（清屏色） */
    YIA_THEME_COLOR_PANEL,      /* 面板/轨道底衬 */
    YIA_THEME_COLOR_ACCENT,     /* 高亮：进度/频谱/选中 */
    YIA_THEME_COLOR_TEXT,       /* 主文字 */
    YIA_THEME_COLOR_DIM,        /* 次要文字/图标 */
    YIA_THEME_COLOR_DIVIDER,    /* 分割线 */
    YIA_THEME_COLOR_WARN,       /* 警告 */
    YIA_THEME_COLOR_BG_TOP,     /* 背景渐变上端（星空底） */
    YIA_THEME_COLOR_BG_BOTTOM,  /* 背景渐变下端（地平线微光） */
    YIA_THEME_COLOR_SCRIM,      /* 文字衬底/压暗遮罩（配 alpha 使用） */
    YIA_THEME_COLOR_SHADOW,     /* 投影/描边阴影（配 alpha 使用） */
    YIA_THEME_COLOR_ACCENT_2,   /* 次强调：频谱渐变另一端 */
    YIA_THEME_COLOR_ACCENT_SOFT,/* 柔和强调：光晕/轨道/未选中 */
    YIA_THEME_COLOR_FOCUS,      /* 焦点/悬停高亮 */
    YIA_THEME_COLOR_COUNT
};

typedef struct yia_host_api_s
{
    uint32_t size;          /* sizeof(yia_host_api_t)，向前兼容 */
    uint32_t api_version;   /* YIA_PLUGIN_API_VERSION */

    /* ---- 播放控制 ---- */

    /* 开始播放（从暂停/停止状态恢复） */
    void (*play)(void* host);
    /* 暂停播放（保持位置） */
    void (*pause)(void* host);
    /* 切换播放/暂停 */
    void (*toggle_pause)(void* host);
    /* 切换到下一首（按当前循环模式） */
    void (*next_track)(void* host);
    /* 切换到上一首 */
    void (*prev_track)(void* host);
    /* 跳转到指定秒数（自动钳制到 0..duration） */
    void (*seek)(void* host, double seconds);
    /* 当前播放位置（秒） */
    double (*get_position)(void* host);
    /* 当前曲目时长（秒）；0 = 无曲目 */
    double (*get_duration)(void* host);
    /* 播放状态：YIA_STATE_STOPPED / PLAYING / PAUSED */
    int (*get_state)(void* host);
    /* 当前音量 0..1 */
    float (*get_volume)(void* host);
    /* 设置音量 0..1（触发 YIA_EVENT_VOLUME） */
    void (*set_volume)(void* host, float volume);
    /* 当前播放速度倍率 */
    float (*get_speed)(void* host);
    /* 设置播放速度 0.5..2.0（音调不变） */
    void (*set_speed)(void* host, float speed);
    /* 当前循环模式：YIA_LOOP_OFF / ALL / ONE / RANDOM */
    int (*get_loop_mode)(void* host);
    /* 设置循环模式 */
    void (*set_loop_mode)(void* host, int mode);

    /* ---- 播放列表 ---- */

    /* 列表曲目总数 */
    int (*get_track_count)(void* host);
    /* 当前播放曲目索引；-1 = 未播放 */
    int (*get_current_index)(void* host);
    /* 获取指定索引曲目的文件路径（UTF-8）；越界返回 NULL */
    const char* (*get_track_path)(void* host, int index);
    /* 加载并播放指定索引曲目（autoplay=0 时加载但不播放） */
    void (*load_track)(void* host, int index, int autoplay);
    /* 批量添加音频文件/目录（自动过滤扩展名+去重） */
    void (*add_paths)(void* host, const char* const* paths, int count);

    /* ---- 元数据与歌词 ---- */

    /* 获取当前曲目完整信息（标题/艺术家/专辑/时长/索引）；成功返回 1 */
    int (*get_track_info)(void* host, yia_track_info_t* out);
    /* 当前曲目歌词行数；无歌词返回 0 */
    int (*get_lyrics_line_count)(void* host);
    /* 获取指定歌词行的时间戳（秒） */
    double (*get_lyrics_line_time)(void* host, int index);
    /* 获取指定歌词行的文本（UTF-8） */
    const char* (*get_lyrics_line_text)(void* host, int index);
    /* 二分查找：播放位置对应的当前行索引；未开始返回 -1 */
    int (*find_lyrics_line)(void* host, double position);

    /* 增强 LRC 逐词时间（v20）；普通 LRC 返回 0 个词 */
    int (*get_lyrics_word_count)(void* host, int line_index);
    double (*get_lyrics_word_time)(void* host, int line_index, int word_index);
    const char* (*get_lyrics_word_text)(void* host, int line_index, int word_index);

    /* ---- 频谱数据（供定制可视化） ---- */

    /* 当前频谱幅值数组（长度 = get_spectrum_bar_count，值 0..1） */
    const float* (*get_spectrum_bars)(void* host);
    /* 频谱条数（随窗口宽度自适应，32~160） */
    int (*get_spectrum_bar_count)(void* host);
    /* 整体能量 0..1（所有条加权平均，用于呼吸灯/辉光等） */
    float (*get_spectrum_energy)(void* host);
    /* 时域波形（单声道，最多 512 采样）；返回实际写入数量 */
    int (*get_waveform)(void* host, float* out, int max_count);

    /* ---- 配置只读（键名同 yiamusic.ini；未知键返回 fallback） ---- */

    /* 读取整型配置（如 "window_width"、"fft_size"、"spectrum_bars"） */
    int (*get_config_int)(void* host, const char* key, int fallback);
    /* 读取浮点配置（如 "spectrum_sensitivity"、"default_volume"） */
    float (*get_config_float)(void* host, const char* key, float fallback);
    /* 读取字符串配置（如 "font_path"、"music_dir"） */
    const char* (*get_config_string)(void* host, const char* key, const char* fallback);

    /* ---- 绘制原语（仅 on_draw 内有效；rgba[4] = r,g,b,a，各分量 0..1） ---- */

    /* 实心矩形 */
    void (*draw_quad)(void* host, float x, float y, float w, float h, const float rgba[4]);
    /* 圆角矩形 */
    void (*draw_rounded_rect)(void* host, float x, float y, float w, float h,
                              float radius, const float rgba[4]);
    /* 实心圆 */
    void (*draw_circle)(void* host, float x, float y, float radius, const float rgba[4]);
    /* UTF-8 文本渲染（FreeType 光栅化，GPU 合批） */
    void (*draw_text)(void* host, float x, float y, const char* utf8,
                      float size_px, const float rgba[4]);
    /* 测量 UTF-8 文本像素宽度 */
    float (*measure_text)(void* host, const char* utf8, float size_px);
    /* 窗口客户区尺寸（逻辑像素，已扣 DPI 缩放） */
    void (*get_window_size)(void* host, int* out_w, int* out_h);

    /* ---- 反馈 ---- */

    /* 屏幕顶部居中弹出临时提示条（约 2.2 秒后消失） */
    void (*toast)(void* host, const char* utf8);
    /* 写入宿主日志（等级 = INFO） */
    void (*log)(void* host, const char* utf8);

    /* ---- 内置 UI 组件（立即模式，仅 on_draw 内调用） ----
     * id 在插件内需唯一；悬停自动屏蔽窗口拖拽与进度条热区。
     * 所有 x/y/w/h 为 1280×800 基准坐标，宿主等比缩放。 */

    /* 按钮：点击释放时返回 1（否则 0） */
    int (*ui_button)(void* host, uint64_t id, float x, float y,
                     float w, float h, const char* label);
    /* 复选框：切换勾选状态；返回新状态（通过 checked 指针就地修改） */
    int (*ui_checkbox)(void* host, uint64_t id, float x, float y,
                       const char* label, int* checked);
    /* 滑杆：返回当前值（min_value..max_value）；拖动中实时更新 */
    float (*ui_slider)(void* host, uint64_t id, float x, float y, float width,
                       float value, float min_value, float max_value);
    /* 进度条（纯展示，不可交互） */
    void (*ui_progress_bar)(void* host, float x, float y, float width,
                            float ratio, const float rgba[4]);
    /* 胶囊标签（自适应宽度，纯展示） */
    void (*ui_badge)(void* host, float x, float y,
                     const char* text, const float rgba_text[4]);

    /* ---- 插件共享配置（持久化 plugins/plugins.cfg） ----
     * 键值均为 UTF-8；按"插件名.键名"加前缀避免冲突。
     * config_set 立即落盘；config_get 无该键时返回 fallback。 */

    /* 读取插件配置 */
    const char* (*config_get)(void* host, const char* key, const char* fallback);
    /* 写入插件配置（立即持久化） */
    void (*config_set)(void* host, const char* key, const char* value);

    /* ---- 音效控制（10 段均衡器，主线程调用与解码线程互斥） ---- */

    /* 均衡器段数（固定 10） */
    int (*get_eq_band_count)(void* host);
    /* 读取指定段当前增益 dB（-12..+12）；band 越界返回 0 */
    float (*get_eq_gain)(void* host, int band);
    /* 设置指定段增益 dB（-12..+12，立即生效，无瞬态） */
    void (*set_eq_gain)(void* host, int band, float db);

    /* ---- 封面图 ---- */

    /* 当前曲目是否有内嵌封面 */
    int (*has_album_art)(void* host);
    /* 绘制封面（拉伸填充到指定矩形） */
    void (*draw_album_art)(void* host, float x, float y,
                           float w, float h, float alpha);

    /* v8 第三梯队：插件纹理上传。
       create_texture: 用 RGBA 像素创建 GPU 纹理（一次性上传），返回句柄，失败 NULL。
       destroy_texture: 释放（插件退出前应释放；宿主在程序退出时兜底清理泄漏项）。
       draw_texture: 本帧排队绘制纹理四边形（同纹理连续绘制自动合并批次）。 */
    void* (*create_texture)(void* host, int width, int height, const unsigned char* rgba);
    void (*destroy_texture)(void* host, void* texture);
    void (*draw_texture)(void* host, void* texture, float x, float y, float w, float h, float alpha);

    /* v11 第三梯队：多语言/主题。
       get_theme_color: 返回当前主题某颜色槽（YIA_THEME_COLOR_*，静态存储，4 分量 RGB+alpha）。
       get_ui_text: 返回内置文案表对应语言的文本；未知 key 原样返回（插件可作 fallback）。
         宿主按键 T 循环主题；yiamusic.ini 的 theme/lang 键在启动时生效。 */
    const float* (*get_theme_color)(void* host, int slot);
    const char* (*get_ui_text)(void* host, const char* key);

    /* v10 第三梯队：网络流媒体。
       open_url: 把一个 http(s):// URL 加入播放列表并立即播放。
         直播流时长未知（进度条显示 LIVE、seek 自动禁用）；插件可拿它做电台/直链推送。 */
    void (*open_url)(void* host, const char* url);

    /* v9 第三梯队：插件 Shader。
       create_plugin_shader: 用插件片元 HLSL 创建自定义管线，返回 id（0..7），失败 -1。
         顶点由宿主内置（像素坐标 + 局部 UV）；片元入口固定为
         float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target；
         片元统一缓冲约定（字段名与顺序勿改，cbuffer YIA_UB : register(b0, space3)）：
         float4 u_rect        绘制矩形 x,y,w,h，像素
         float4 u_resolution  窗口宽、高
         float4 u_time_energy 时间秒、频谱能量 0..1、0、0
       destroy_plugin_shader: 释放管线（插件退出前应释放；宿主退出兜底）。
       draw_plugin_shader: 本帧排队绘制矩形区域（同管线连续绘制自动合并批次）。 */
    int (*create_plugin_shader)(void* host, const char* fragment_hlsl);
    void (*destroy_plugin_shader)(void* host, int pipeline_id);
    void (*draw_plugin_shader)(void* host, int pipeline_id, float x, float y, float w, float h);

    /* ---- 收藏 ---- */

    /* 指定索引曲目是否已收藏 */
    int (*is_favorite)(void* host, int index);
    /* 切换收藏状态（立即持久化 yiamusic.favorites） */
    void (*toggle_favorite)(void* host, int index);

    /* ---- 歌词偏移 ---- */

    /* 当前歌词偏移秒（-10..+10，正值歌词提前） */
    double (*get_lyrics_offset)(void* host);
    /* 设置歌词偏移秒 */
    void (*set_lyrics_offset)(void* host, double offset);

    /* ---- 引擎输入快照（on_draw 内读取即为当帧状态） ---- */

    /* 鼠标位置（客户区坐标）与是否在窗口内 */
    void (*get_mouse_state)(void* host, float* out_x, float* out_y, int* out_inside);
    /* 左键是否按住 */
    int (*get_mouse_left)(void* host);
    /* 左键本帧按下沿（按住→松开的瞬间为 0，松开→按住的瞬间为 1） */
    int (*get_mouse_pressed)(void* host);
    /* 左键本帧释放沿 */
    int (*get_mouse_released)(void* host);
    /* 右键是否按住 */
    int (*get_mouse_right)(void* host);
    /* 右键本帧按下沿（右键菜单触发用，配合 ui_menu） */
    int (*get_mouse_right_pressed)(void* host);
    /* 自上次读取以来的累计滚轮增量（读取后清零） */
    float (*get_mouse_wheel)(void* host);
    /* 标记鼠标在自绘交互区上（宿主屏蔽窗口拖拽与进度条热区） */
    void (*mark_plugin_ui_hover)(void* host);
    /* 标记正在拖进度条（宿主暂缓"播完自动切歌"） */
    void (*set_progress_dragging)(void* host, int dragging);

    /* ---- A-B 循环 / 睡眠定时 ---- */

    /* A-B 循环是否激活 */
    int (*get_ab_active)(void* host);
    /* A-B 循环起点（秒） */
    double (*get_ab_start)(void* host);
    /* A-B 循环终点（秒）；未设终点返回 -1 */
    double (*get_ab_end)(void* host);
    /* 睡眠定时剩余分钟（0 = 关闭） */
    int (*get_sleep_minutes)(void* host);
    /* 睡眠定时到期时刻（单调秒；0 = 关闭） */
    double (*get_sleep_deadline)(void* host);

    /* ---- 提示 / 视觉 / 时间 ---- */

    /* 读取宿主缓存的 toast 文本与剩余比例；无活跃 toast 返回 0 */
    int (*get_toast)(void* host, char* out_text, int out_size, float* out_age_ratio);
    /* 当前频谱视觉风格 id（0=频谱 1=彗星 2=波形 3=环形，≥4 = 插件注册） */
    int (*get_visual_style)(void* host);
    /* 设置频谱视觉风格 */
    void (*set_visual_style)(void* host, int style);
    /* 最近一次用户输入时间（单调秒，用于闲置淡出逻辑） */
    double (*get_last_activity)(void* host);
    /* 格式化秒数为 "m:ss" 或 "h:mm:ss"（内部轮换缓冲，两次调用安全） */
    const char* (*format_time)(void* host, double seconds);

    /* ---- 绘制追加 ---- */

    /* 实心三角形（单色） */
    void (*draw_triangle)(void* host, float x1, float y1, float x2, float y2,
                          float x3, float y3, const float rgba[4]);
    /* 逐顶点颜色三角形（渐隐彗尾等） */
    void (*draw_colored_triangle)(void* host, float x1, float y1, const float rgba1[4],
                                  float x2, float y2, const float rgba2[4],
                                  float x3, float y3, const float rgba3[4]);
    /* 垂直渐变四边形（上色 → 下色） */
    void (*draw_gradient_quad)(void* host, float x, float y, float w, float h,
                               const float rgba_top[4], const float rgba_bottom[4]);
    /* 圆环弧段（角度制，0° 指向 +x，顺时针） */
    void (*draw_ring_arc)(void* host, float center_x, float center_y,
                          float radius_inner, float radius_outer,
                          float start_angle_deg, float end_angle_deg, const float rgba[4]);
    /* 矩形描边（内描边，thickness 向内收缩） */
    void (*draw_rect_outline)(void* host, float x, float y, float w, float h,
                              float thickness, const float rgba[4]);
    /* 超宽文本截断并追加 "..." */
    void (*draw_text_ellipsized)(void* host, float x, float y, const char* utf8,
                                 float size_px, const float rgba[4], float max_width);
    /* 动态文本变体：字形进可淘汰图集页（滚动歌词等长变文字用，避免挤占静态页） */
    void (*draw_text_ellipsized_dynamic)(void* host, float x, float y, const char* utf8,
                                         float size_px, const float rgba[4], float max_width);

    /* ---- 行布局缓存（布局一次、动画仅 scale 变换，零重排） ----
     * 与桌面播放器 scaleX/scaleY 方案一致：create 时栅格化字形并记录顶点，
     * draw 只乘 scale 系数（scale = 目标字号/布局字号，连续浮点），不再每帧
     * 解码/查表/测量/切换字号。max_width > 0 时按 ellipsized 截断。
     * create 返回宿主句柄（NULL 失败）；destroy 必须配对调用；仅 on_draw 内有效。 */
    void* (*line_layout_create)(void* host, const char* utf8, float size_px,
                                int dynamic, float max_width);
    /* 销毁行布局缓存（必须与 create 配对） */
    void (*line_layout_destroy)(void* host, void* layout);
    /* 绘制行布局（scale = 目标字号/布局字号，连续浮点） */
    void (*line_layout_draw)(void* host, void* layout, float x, float y,
                             float scale, const float rgba[4]);

    /* ---- SDK v5 追加 ---- */

    /* 对齐文本：align_h 0=左 1=中 2=右；align_v 0=上 1=中 2=下
       （垂直对齐以 size_px 近似行高；x/y/w/h 为对齐框） */
    void (*draw_text_aligned)(void* host, float x, float y, float w, float h,
                              int align_h, int align_v, const char* utf8,
                              float size_px, const float rgba[4]);
    /* 动态文本变体（非截断）：字形进可淘汰图集页，长动画文本用 */
    void (*draw_text_dynamic)(void* host, float x, float y, const char* utf8,
                              float size_px, const float rgba[4]);
    /* 行布局缓存宽度（布局字号下像素宽）；layout 为 NULL 返回 0 */
    float (*line_layout_width)(void* host, void* layout);
    /* 删除列表曲目：index 越界忽略；删除当前曲会停止播放并复位；
       自动落盘 playlist.m3u8；索引同步（当前/预载序号前移） */
    void (*remove_track)(void* host, int index);
    /* 是否全屏（与内置 F11 状态一致） */
    int (*is_fullscreen)(void* host);
    /* exe 所在目录（尾部带目录分隔符；归宿主所有，勿释放） */
    const char* (*get_runtime_dir)(void* host);

    /* ---- SDK v5：格式化日志与内存分配 ---- */

    /* 格式化日志：level 用 YIA_LOG_* 常量；与宿主共享等级配置与输出流。
       任意线程可调，宿主内部自加锁 */
    void (*log_ex)(void* host, int level, const char* fmt, ...);
    /* 宿主内存分配器（对齐 16 字节）；free 必须配对调用。
       用于长生命周期缓冲（如封面像素等需宿主接收的对象） */
    void* (*alloc)(void* host, size_t size);
    /* 释放 alloc 分配的内存 */
    void (*free_fn)(void* host, void* ptr);

    /* ---- SDK v6：第一梯队追加 ---- */

    /* 封面图高级绘制：mode 0=拉伸填充 1=保持比例居中裁剪 2=圆角遮罩 */
    void (*draw_album_art_ex)(void* host, float x, float y, float w, float h, int mode);

    /* 播放队列操作：移动曲目位置（from 到 to），自动修正 current_index，
       操作后触发 YIA_EVENT_QUEUE_CHANGED 并落盘 playlist.m3u8 */
    void (*queue_move)(void* host, int from, int to);
    /* 移除指定曲目（当前播放曲目不可移除），索引自动修正 */
    void (*queue_remove)(void* host, int index);
    /* Fisher-Yates 随机打乱全部曲目（当前曲目追踪新位置） */
    void (*queue_shuffle)(void* host);

    /* 注册 DSP 音频处理回调（每插件一个槽位，重复注册覆盖）。
       解码线程在 EQ 之后、PCM 入环形队列之前调用。
       实时约束：禁止阻塞 / 分配 / 文件 IO——只做纯数学变换。 */
    void (*register_dsp)(void* host, yia_dsp_fn fn, void* userdata);

    /* 右键菜单：立即模式。
       items 为 UTF-8 字符串数组（count 条）；调用时绘制菜单并检测命中。
       返回选中项索引（0..count-1）；未选中/关闭返回 -1。
       菜单打开期间自动屏蔽窗口拖拽与进度条热区。
       打开/关闭由调用方控制（如检测 get_mouse_right_pressed 切换菜单可见状态）。 */
    int (*ui_menu)(void* host, uint64_t id, float x, float y,
                   const char* const* items, int count);

    /* 文本输入框：立即模式。
       buf 归插件所有（就地修改，UTF-8）；buf_size 为缓冲区大小。
       focused=1 时宿主开启文本输入模式（SDL_StartTextInput），
       键盘输入字符自动追加到 buf、退格自动删除（含 UTF-8 多字节回退）。
       返回当前 focus 状态（点击框内=1，点外部=0）。
       建议按返回值切换边框颜色，提示用户当前输入目标。 */
    int (*ui_text_input)(void* host, uint64_t id, float x, float y,
                         float w, float h, char* buf, int buf_size, int focused);

    /* ---- SDK v7：第二梯队 ---- */

    /* 注册自定义频谱视觉风格：name 为 UTF-8；成功返回 style_id（4 起），
       失败返回 -1。注册后进 V 键循环；style == 返回 id 时宿主跳过内置视觉
       绘制（builtin_ui 不再画频谱区），插件在 on_draw 中通过
       get_visual_style() 判断是否接管绘制。 */
    int (*register_visual_style)(void* host, const char* name);
    /* 已注册插件视觉风格数量（含内置前的序号偏移） */
    int (*get_visual_style_count)(void* host);
    /* 指定插件风格名（index 0..count-1；归宿主所有，勿释放） */
    const char* (*get_visual_style_name)(void* host, int index);

    /* 播放历史：out 为插件数组（最多 max 条），最近播放在前；
       played_at 为单调秒（可跨曲目比较）。返回写入条数（0 = 无历史） */
    int (*get_play_history)(void* host, yia_play_entry_t* out, int max);

    /* 当前曲目音频格式：写回码率 bps / 采样率 / 声道数 / codec 短名
       （如 "flac"、"mp3"）；无曲目返回 0 */
    int (*get_audio_format)(void* host, int* out_bit_rate, int* out_sample_rate,
                            int* out_channels, const char** out_codec);

    /* EQ 预设管理（持久化 exe 目录 eq_presets.cfg）：
       save 成功返回 1（重名覆盖）；load 成功返回 1 并立即应用
       （触发 YIA_EVENT_EQ_CHANGED）。 */
    int (*eq_save_preset)(void* host, const char* name);
    int (*eq_load_preset)(void* host, const char* name);
    /* 预设数量与名称（index 0..count-1；归宿主所有，勿释放） */
    int (*eq_preset_count)(void* host);
    const char* (*eq_preset_name)(void* host, int index);

    /* 注册热键：key 为 SDL_Keycode，mod 为 SDL_Keymod（0 = 无修饰）。
       命中时向全部插件广播 YIA_EVENT_HOTKEY（data = const int* cmd_id）。
       同 key+mod 重复注册覆盖；返回 1 成功（表满返回 0） */
    int (*register_hotkey)(void* host, int key, int mod, int cmd_id);

    /* ---- SDK v12：主题 / UI 度量 / 窗口控制 ---- */

    /* 主题数量与名称（index 0..count-1；字符串归宿主所有） */
    int (*get_theme_count)(void* host);
    const char* (*get_theme_name)(void* host, int index);
    /* 当前主题索引 / 切换主题（立即刷新背景与内置 UI 的主题色） */
    int (*get_theme)(void* host);
    void (*set_theme)(void* host, int index);
    /* 读取 UI 度量；out 由调用方提供，函数内清零后填充 */
    void (*get_ui_metrics)(void* host, yia_ui_metrics_t* out);
    /* 窗口控制：尺寸（会按 min/max 钳制）/ 全屏切换 / 最小化 */
    void (*set_window_size)(void* host, int width, int height);
    void (*toggle_fullscreen)(void* host);
    void (*minimize_window)(void* host);

    /* 按索引读取曲目元数据（标题/艺术家/专辑/时长）：
       首次调用惰性读标签并按路径缓存，之后命中缓存；越界/无曲目返回 0 */
    int (*get_track_info_at)(void* host, int index, yia_track_info_t* out);
    /* 收藏列表：数量 / 第 index 个收藏的路径（UTF-8，归宿主所有） */
    int (*get_favorite_count)(void* host);
    const char* (*get_favorite_path)(void* host, int index);

    /* 绘制增强（v12）：圆角矩形描边 / 线段 / 文字投影 */
    void (*draw_rounded_rect_outline)(void* host, float x, float y, float w, float h,
                                      float radius, float thickness, const float rgba[4]);
    void (*draw_line)(void* host, float x1, float y1, float x2, float y2,
                      float thickness, const float rgba[4]);
    void (*draw_text_shadow)(void* host, float x, float y, const char* utf8,
                             float size_px, const float rgba[4], float offset_px);

    /* 交互组件（v12）：标签页 / 垂直滑块 / 悬浮提示 */
    /* 标签页：labels 为 count 个字符串；返回点击索引（-1 无点击），点击时写回 *current */
    int (*ui_tabs)(void* host, uint64_t id, float x, float y, float w, float h,
                   const char* const* labels, int count, int* current);
    /* 垂直滑块：value 0..1；返回 1 表示悬停/拖动中，拖动时写回 *value */
    int (*ui_slider_vertical)(void* host, uint64_t id, float x, float y,
                              float w, float h, float* value);
    /* 悬浮提示卡片：在 (x,y) 显示 text（自动贴边），立即模式、调用方每帧调用 */
    void (*ui_tooltip)(void* host, float x, float y, const char* text);

    /* 插件数据目录：<exe>/plugins/data/<plugin_name>/，不存在则创建；
       成功返回 1 并写出带尾分隔符的路径（out 由调用方提供） */
    int (*get_plugin_data_dir)(void* host, const char* plugin_name, char* out, int out_size);
    /* 插件配置（plugins.cfg）：删除键（返回 1 表示删除成功）/ 键是否存在 */
    int (*config_delete)(void* host, const char* key);
    int (*config_has)(void* host, const char* key);

    /* 文本输入（v12）：程序化聚焦（无需点击），成功后宿主把键入字符写入 buf；
       cap 含结尾 NUL。end 释放焦点；is_active 查询当前是否有输入焦点。 */
    int (*begin_text_input)(void* host, char* buf, int cap);
    void (*end_text_input)(void* host);
    int (*is_text_input_active)(void* host);

    /* 退出宿主（v13）：走正常退出流程（保存状态/停止播放）；插件自绘关闭按钮用 */
    void (*request_quit)(void* host);

    /* 星空参数（v14）：实时调整背景星点/流星/星云；均为 0..1（速度 0..3、亮度 0..2） */
    void (*set_starfield)(void* host, float density, float twinkle,
                          float speed, float brightness, float meteor, float nebula);
    /* 读取当前星空参数（density, twinkle, speed, brightness, meteor, nebula） */
    int (*get_starfield)(void* host, float out_values[6]);


    /* 指定主题的槽位颜色（v16，用于主题色板/预览，不切换当前主题） */
    const float* (*get_theme_color_at)(void* host, int theme_index, int slot);

    /* UI 图层（v20）：0 最底 .. 1 最上；同一层内保持提交顺序 */
    void (*set_layer)(void* host, float z);
    void (*set_ui_alpha)(void* host, float alpha);
    void (*set_ui_offset)(void* host, float dx, float dy);
    void (*set_ui_scale)(void* host, float scale);
} yia_host_api_t;

/* ============================================================
 * 插件回调（yia_plugin_callbacks_t）
 * ============================================================
 * 全部可空（NULL = 不关心该事件）。宿主按 priority 升序依次调用。
 * 崩溃经 SEH 隔离：单个插件回调崩溃只禁用该插件，不影响宿主。
 */
typedef struct yia_plugin_callbacks_s
{
    /* 通用事件广播。
       event 为 YIA_EVENT_* 枚举值；data 指向的类型见枚举注释。
       常见用途：TRACK_START 时弹 toast、STATE_CHANGED 时更新状态栏等 */
    void (*on_event)(void* userdata, int event, const void* data);

    /* 曲目元数据就绪（手动切歌 / 无缝接歌自动切换后立即触发）。
       info 包含标题/艺术家/专辑/时长/索引/总数。
       注意：无缝接歌也会触发，此时旧曲仍在播放尾部 */
    void (*on_metadata)(void* userdata, const yia_track_info_t* info);

    /* 键盘事件。返回 1 = 拦截（宿主快捷键与后续插件不再处理）。
       key 为 SDL_Keycode（如 SDLK_SPACE = ' '），scancode 为 SDL_Scancode，
       mod 为 SDL_Keymod 位组合（SDL_KMOD_CTRL 等），repeat 非 0 = 长按重复 */
    int (*on_key)(void* userdata, int key, int scancode, int mod, int repeat);

    /* 每帧自绘。在宿主内置 UI 之后调用（builtin_ui = 0 时为唯一界面层）。
       仅此回调内可调用绘制类函数（draw 系列与 ui 系列组件、measure_text 等）。
       window_w 和 window_h 为当前窗口逻辑尺寸。 */
    void (*on_draw)(void* userdata, void* host, float window_w, float window_h, double time);

    /* 背景绘制（在 clear 后、频谱/UI 之前调用）。
       ini builtin_background = 0 时宿主跳过渐变+星空管线，纯黑 clear。
       插件在此回调中用 draw_* 原语画自定义背景（渐变/星空/图片等） */
    void (*on_background)(void* userdata, void* host, float window_w, float window_h, double time);

    /* 每帧频谱数据推送（宿主渲染前调用）。
       bars/peaks 长度均为 bar_count、取值 0..1；energy 为 0..1 整体能量。
       数组归宿主所有，仅本次回调内有效；此回调内禁止调用绘制类函数。
       需要持续显示时应拷贝数据（或改用 get_spectrum_bars 查询） */
    void (*on_spectrum)(void* userdata, const float* bars, int bar_count,
                        const float* peaks, float energy);
} yia_plugin_callbacks_t;

/* ============================================================
 * 插件描述（yia_plugin_desc_t）
 * ============================================================
 * yia_plugin_query() 返回此结构体的指针（指向 DLL 内静态存储）。
 */
typedef struct yia_plugin_desc_s
{
    uint32_t api_version;      /* 本插件编译时的 YIA_PLUGIN_API_VERSION（宿主按此协商） */
    const char* name;          /* 插件名（日志与错误报告用；也是配置前缀建议值） */
    const char* version;       /* 版本字符串（如 "1.0.0"） */
    const char* author;        /* 作者 */
    const char* description;   /* 功能描述 */
    int priority;              /* 越小越先加载/先收到回调（内置 builtin_ui = 0） */

    /* 创建实例（必需）。返回 NULL = 放弃加载该 DLL（记日志）。
       api = 宿主函数表（保存下来，后续所有调用通过它）；
       host = 宿主句柄（所有宿主函数的首参）；
       host_api_size = sizeof(yia_host_api_t)，供向前兼容校验 */
    void* (*create)(const yia_host_api_t* api, void* host, uint32_t host_api_size);

    /* 销毁实例（可空）。宿主退出或插件被禁用时调用 */
    void (*destroy)(void* userdata);

    /* 回调集合 */
    yia_plugin_callbacks_t cbs;
} yia_plugin_desc_t;

/* ---------- 唯一必需导出 ----------
 * 宿主加载 DLL 后首先调用此函数，并从自身版本向下逐级重试（版本协商）。
 * 参数 host_api_version = 宿主正在询问的接口版本。
 * 返回的 desc 指针必须指向 DLL 内的静态存储（不可返回栈/堆分配）。
 * 插件应返回 NULL 表示不认该版本；返回 desc 时 desc.api_version 必须等于被询问的版本。
 * 只认编译时版本的旧插件无需修改：宿主会回退到它能接受的版本并按前缀兼容加载。 */
typedef const yia_plugin_desc_t* (*yia_plugin_query_fn)(uint32_t host_api_version);

#ifdef __cplusplus
}
#endif

#endif /* YIA_PLUGIN_H */

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "yia_plugin.h"
#include "yia_ui.h"
#include <SDL3/SDL.h>
#include "ui_theme.h"
#include "ui_backdrop.h"
#include "ui_layout.h"
#include "ui_draw.h"
#include "ui_panels.h"
#include "ui_settings.h"
#ifdef _WIN32
#include <windows.h>   /* GetTickCount64: frame-snapshot monotonic marker */
static unsigned long long yia_tick64(void) { return GetTickCount64(); }
#else
static unsigned long long yia_tick64(void) { return (unsigned long long)SDL_GetTicks(); }
#endif

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>   /* getenv: YIA_UI_DEBUG 控件矩形调试视图 */

/*
 * 内置界面插件（builtin_ui.dll）：
 * 宿主核心只提供引擎（窗口/渲染/音频/解码/状态），全部界面绘制与鼠标交互
 * 都在本插件内完成 —— 与第三方插件地位相同，只是随主程序默认部署。
 * ini `builtin_ui = 0` 时宿主跳过加载本插件，界面完全交给第三方插件。
 *
 * 内容（自原 ui.c 全量移植，经宿主 API 调用）：
 * - 底部悬浮进度线（点击/拖拽 seek、拖拽时门控自动连播）+ 两端时间
 * - A-B 区间高亮、睡眠定时倒计时、临时提示（toast）渲染
 * - 左上角编辑式曲目信息（收藏 ♥ 心形几何标记）+ 左下快捷键提示
 * - 播放列表面板（Tab 开关/滚轮/点击切歌）
 * - 四种频谱视觉（频谱条/彗星/波形/环形，V 或 1-4 切换）
 * - 歌词三行滚动（含偏移）、悬停淡入淡出
 */

/* 键码（与宿主 SDL_Keycode 一致；插件不依赖 SDL 头） */
#define YIA_KEY_TAB 9
#define YIA_KEY_ESCAPE 27
#define YIA_KEY_RETURN 13
#define YIA_KEY_KP_ENTER 0x40000058
#define YIA_KEY_UP 0x40000052
#define YIA_KEY_DOWN 0x40000051
#define YIA_KEY_HOME 0x4000004A
#define YIA_KEY_END 0x4000004D
#define YIA_KEY_PAGEUP 0x4000004B
#define YIA_KEY_PAGEDOWN 0x4000004E
#define YIA_KEY_F1 0x4000003A
#define YIA_KEY_F2 0x4000003B
#define YIA_KEY_F3 0x4000003C
#define YIA_KEY_F4 0x4000003D
#define YIA_KEY_F8 0x40000041
#define YIA_KEY_F9 0x40000042
#define YIA_KEY_F11 0x40000044
#define YIA_KEY_I 0x69
#define YIA_KEY_LEFT 0x40000050
#define YIA_KEY_RIGHT 0x4000004F
#define YIA_KEY_DELETE 127

static const yia_host_api_t* api = NULL;
static void* host = NULL;

/* 歌词动效：0 plain / 1 pop / 2 ripple / 3 neon / 4 ink */
static int g_lyrics_fx = 1;

int ui_lyrics_fx_current(void)
{
    return g_lyrics_fx;
}

void ui_lyrics_fx_set(int fx)
{
    if (fx < 0 || fx > 5)
    {
        return;
    }
    g_lyrics_fx = fx;
    if (api != NULL)
    {
        char value[16];
        SDL_snprintf(value, sizeof(value), "%d", fx);
        api->config_set(host, "builtin_ui.lyrics_fx", value);
    }
}

/* ---------- 主题与状态（插件自有） ----------
 * 颜色统一由 ui_theme 令牌层提供（accent -> accent2 渐变 / 语义槽），
 * 本文件不再出现颜色字面量。 */

/* ---------- 布局令牌（几何全部来自 ui_layout_t；本文件只读结果） ---------- */
static ui_layout_t g_layout;

/* ---------- UI 状态组件（ui_state_t：淡入动画 / 帧间隔 内聚） ---------- */
typedef struct ui_state_s
{
    float  bar_alpha;            /* 底部栏淡入淡出进度 */
    int    bar_hovered;          /* 鼠标位于进度交互区 */
    double last_frame_time;      /* 上一帧宿主时间（帧间隔用） */
} ui_state_t;

static ui_state_t g_ui;

#define UI_SCALE          (g_layout.scale)
#define UI_ROW_H          (g_layout.row_h)
#define BAR_ALPHA         (g_ui.bar_alpha)
#define BAR_HOVERED       (g_ui.bar_hovered)
#define LAST_FRAME_TIME   (g_ui.last_frame_time)

/* 帧级缓存：时间文本/宽度（整秒或缩放变化才重测）与模式标签宽度（切模式/缩放变化才重测） */

/* 歌词行布局缓存（5 槽，对应 center-2..center+2）：行文本变化才重建，
   动画期间仅 line_layout_draw 的 scale 变换，零重排 */
struct lyrics_slot_s
{
    void* layout;
    char text[512];
    float max_width;
};
/* ---------- 歌词组件（lyrics_view_t：滚动动画 + 槽位 + 布局缓存内聚） ---------- */
typedef struct lyrics_view_s
{
    float scroll;                 /* 当前滚动偏移 */
    float scroll_start, scroll_target, scroll_t;   /* 滚动动画（缓动插值） */
    float line_height;            /* 行高 = 基准 × UI_SCALE */
    float fade;
    int   current;                /* 当前歌词行索引 */
    struct lyrics_slot_s slots[7];  /* center-3..center+3 槽位布局缓存 */
} lyrics_view_t;

static lyrics_view_t g_lyrics;

#define LYRICS_SCROLL       (g_lyrics.scroll)
#define LYRICS_SCROLL_START (g_lyrics.scroll_start)
#define LYRICS_SCROLL_TARGET (g_lyrics.scroll_target)
#define LYRICS_SCROLL_T     (g_lyrics.scroll_t)
#define LYRICS_LINE_HEIGHT  (g_lyrics.line_height)
#define LYRICS_FADE         (g_lyrics.fade)
#define LYRICS_CURRENT      (g_lyrics.current)
#define LYRICS_SLOTS        (g_lyrics.slots)

/* ---------- 频谱组件（spectrum_view_t：回调写入副本 + 风格切换） ---------- */
typedef struct spectrum_view_s
{
    float bars[256];       /* on_spectrum 写入的副本 */
    float peaks[256];
    int   count;
    float energy;
} spectrum_view_t;

static spectrum_view_t g_spectrum;

#define SPECTRUM_BARS       (g_spectrum.bars)
#define SPECTRUM_PEAKS      (g_spectrum.peaks)
#define SPECTRUM_COUNT      (g_spectrum.count)
#define SPECTRUM_ENERGY     (g_spectrum.energy)

/* ---------- 列表组件（playlist_view_t：面板几何 + 滚动 + 滑入动画 + 行缓存） ---------- */
typedef struct playlist_view_s
{
    float panel_x, panel_y, panel_w, panel_h;   /* 面板几何（含滑入动画偏移） */
    float content_y;                            /* 内容区起始 Y */
    int   visible_rows;
    int   open;
    float anim;                                 /* 滑入/滑出动画进度 */
    float scroll;
    int   hover;                                /* 悬停行索引 */
    float hover_anim;                           /* 悬停高亮淡入淡出 0..1 */
    int   scrollbar_drag;
    float scrollbar_grab;
    int   track_count;                         /* 帧首快照，绘制多处共用 */
    int   duration_track_count;                /* 总时长缓存的曲目数（变化才重算） */
    float total_duration;                      /* 列表总时长（秒） */
} playlist_view_t;

static playlist_view_t g_list;

#define LIST_PANEL_X       (g_list.panel_x)
#define LIST_PANEL_Y       (g_list.panel_y)
#define LIST_PANEL_W       (g_list.panel_w)
#define LIST_PANEL_H       (g_list.panel_h)
#define LIST_CONTENT_Y     (g_list.content_y)
#define LIST_VISIBLE_ROWS  (g_list.visible_rows)
#define LIST_OPEN          (g_list.open)
#define LIST_ANIM          (g_list.anim)
#define LIST_SCROLL        (g_list.scroll)
#define LIST_HOVER         (g_list.hover)
#define LIST_HOVER_ANIM    (g_list.hover_anim)
#define LIST_SCROLLBAR_DRAG (g_list.scrollbar_drag)
#define LIST_SCROLLBAR_GRAB (g_list.scrollbar_grab)
#define LIST_TRACK_COUNT   (g_list.track_count)

/* ---------- 列表行右键菜单（坐标存 1280×800 基准值） ---------- */
static int g_ctx_open;
static int g_ctx_row = -1;
static float g_ctx_x;
static float g_ctx_y;

/* ---------- 键盘导航 / 帮助层 ---------- */
static int g_help_open;          /* F1 帮助层 */

/* UI 节点树（v17）：顶层界面全部走节点，z 决定遮挡，节点动画统一 update */
static yia_ui_context_t g_ui_ctx;
static yia_ui_node_t* g_ui_root;
static yia_ui_node_t* g_ui_backdrop;
static yia_ui_node_t* g_ui_visual;
static yia_ui_node_t* g_ui_empty;
static yia_ui_node_t* g_ui_base;
static yia_ui_node_t* g_ui_playlist;
static yia_ui_node_t* g_ui_lyrics;
static yia_ui_node_t* g_ui_window;
static yia_ui_node_t* g_ui_win_min;
static yia_ui_node_t* g_ui_win_close;
static yia_ui_node_t* g_ui_settings;
static yia_ui_node_t* g_ui_eq;
static yia_ui_node_t* g_ui_fav;
static yia_ui_node_t* g_ui_info;
static yia_ui_node_t* g_ui_history;
static yia_ui_node_t* g_ui_toast;
static yia_ui_node_t* g_ui_lyrics_panel;
static yia_ui_node_t* g_ui_help;
static yia_ui_node_t* g_ui_debug;
static double g_ui_last_time;
static double g_ui_frame_time;
static int g_info_open;          /* I 音频信息卡 */
static int g_history_open;       /* F2 最近播放 */
static int g_history_sel;        /* 最近播放选中行 */
static int g_eq_open;            /* E 均衡器 */
static int g_eq_sel;             /* 均衡器选中段 */
static char g_eq_preset_label[64]; /* 当前 EQ 预设名（空 = 自定义） */
static int g_settings_open;      /* F3 设置面板 */
static int g_settings_tab;       /* 设置面板当前页 */
static int g_fav_open;           /* F4 收藏面板 */
static int g_fav_sel;            /* 收藏面板选中项 */
static int g_search_open;        /* / 搜索 */
static char g_search_query[128];
static char g_search_last[128];
static int g_search_matches[256];
static int g_search_match_count;
static int g_search_sel;
static int g_lyrics_panel_open;  /* F8 歌词面板 */
static int g_lyrics_sel;         /* 歌词面板选中行 */
static float g_lyrics_panel_scroll;
static int g_filter_mode;        /* 列表内过滤（Ctrl+F，输入写入 g_search_query） */
static int g_test_query_active;  /* YIA_UI_QUERY 预置查询：跳过“输入焦点丢失即关闭” */
static int g_list_sel = -1;      /* 列表键盘选中行（-1 = 无） */
static int g_multi_anchor = -1;  /* 范围选择锚点（Shift+↑↓） */
static int g_multi_active;       /* 多选是否激活 */
#define LIST_MULTI_MAX 1024
static unsigned char g_multi_sel[LIST_MULTI_MAX];
static int g_multi_count;

static void multi_clear(void)
{
    memset(g_multi_sel, 0, sizeof(g_multi_sel));
    g_multi_count = 0;
    g_multi_active = 0;
    g_multi_anchor = -1;
}
static int g_press_row = -1;     /* 左键按下的行（等待松开判定点击/拖拽） */
static int g_drag_active;        /* 行拖拽排序进行中 */
static float g_drag_press_y;     /* 按下时的鼠标 Y（像素） */
static int g_drag_target = -1;   /* 拖拽目标插入位置 */

/* 过滤态：列表显示的是 g_search_matches 的子集；非过滤态行号 == 曲目索引。
   过滤框刚打开、还没输入时显示全部行（空查询不算过滤）。 */
static int list_row_count(void)
{
    if (g_filter_mode && g_search_query[0] != '\0')
    {
        return g_search_match_count;
    }
    return LIST_TRACK_COUNT;
}

static int list_row_track(int row)
{
    if (!g_filter_mode || g_search_query[0] == '\0')
    {
        return row;
    }
    if (row < 0 || row >= g_search_match_count)
    {
        return -1;
    }
    return g_search_matches[row];
}

/* ---------- 浮层登记表（z-order / 互斥 / 显式关闭） ----------
 * 所有浮层状态集中在这里：新增浮层必须加入 ui_overlay_id 与 overlay_state()；
 * 激活时统一关闭其它浮层，避免“靠多个 g_*_open 手工互斥”漏项。 */
typedef enum
{
    OVERLAY_NONE = 0,
    OVERLAY_HELP,
    OVERLAY_SETTINGS,
    OVERLAY_EQ,
    OVERLAY_FAVORITES,
    OVERLAY_INFO,
    OVERLAY_HISTORY,
    OVERLAY_SEARCH,
    OVERLAY_LYRICS_PANEL
} ui_overlay_id;

static const char* overlay_name(ui_overlay_id id)
{
    switch (id)
    {
    case OVERLAY_HELP: return "help";
    case OVERLAY_SETTINGS: return "settings";
    case OVERLAY_EQ: return "eq";
    case OVERLAY_FAVORITES: return "favorites";
    case OVERLAY_INFO: return "info";
    case OVERLAY_HISTORY: return "history";
    case OVERLAY_SEARCH: return "search";
    case OVERLAY_LYRICS_PANEL: return "lyrics-panel";
    default: return "none";
    }
}

static int* overlay_state(ui_overlay_id id)
{
    switch (id)
    {
    case OVERLAY_HELP: return &g_help_open;
    case OVERLAY_SETTINGS: return &g_settings_open;
    case OVERLAY_EQ: return &g_eq_open;
    case OVERLAY_FAVORITES: return &g_fav_open;
    case OVERLAY_INFO: return &g_info_open;
    case OVERLAY_HISTORY: return &g_history_open;
    case OVERLAY_SEARCH: return &g_search_open;
    case OVERLAY_LYRICS_PANEL: return &g_lyrics_panel_open;
    default: return NULL;
    }
}

/* 是否有任意浮层打开（含搜索；用于阻断底层交互） */
static int any_overlay_open(void)
{
    for (int id = (int)OVERLAY_HELP; id <= (int)OVERLAY_LYRICS_PANEL; id++)
    {
        int* state = overlay_state((ui_overlay_id)id);
        if (state != NULL && *state != 0)
        {
            return 1;
        }
    }
    return 0;
}

/* 关闭 Ctrl+F 过滤 / / 搜索：必须结束文本输入，否则宿主会继续捕获键盘 */
static void search_context_close(void)
{
    if (g_filter_mode || g_search_open)
    {
        api->end_text_input(host);
    }
    g_filter_mode = 0;
    g_search_open = 0;
    g_test_query_active = 0;
    g_search_query[0] = '\0';
    g_search_last[0] = '\0';
    g_search_match_count = 0;
}
/* 关闭所有浮层（搜索需要同时结束文本输入） */
static void overlay_close_all(void)
{
    int closed = 0;
    for (int id = (int)OVERLAY_HELP; id <= (int)OVERLAY_LYRICS_PANEL; id++)
    {
        int* state = overlay_state((ui_overlay_id)id);
        if (state != NULL && *state != 0)
        {
            *state = 0;
            closed = 1;
            if (id == (int)OVERLAY_SEARCH)
            {
                api->end_text_input(host);
            }
        }
    }
    search_context_close();
    if (closed)
    {
        api->log_ex(host, YIA_LOG_INFO, "builtin_ui: overlay -> none");
    }
}

/* 激活一个浮层：先显式关闭其它浮层（让位），并记录日志便于回归检查 */
static void overlay_activate(ui_overlay_id id)
{
    if (id == OVERLAY_NONE)
    {
        return;
    }
    for (int other = (int)OVERLAY_HELP; other <= (int)OVERLAY_LYRICS_PANEL; other++)
    {
        if (other == (int)id)
        {
            continue;
        }
        int* state = overlay_state((ui_overlay_id)other);
        if (state != NULL && *state != 0)
        {
            *state = 0;
            if (other == (int)OVERLAY_SEARCH)
            {
                api->end_text_input(host);
            }
        }
    }
    int* state = overlay_state(id);
    if (state != NULL)
    {
        *state = 1;
    }
    if (id == OVERLAY_SEARCH)
    {
        LIST_OPEN = 1;
    }
    else
    {
        /* 排他浮层与列表互斥：显式关闭列表，避免“浮层已打开但被列表挡住”的隐藏状态 */
        LIST_OPEN = 0;
        g_ctx_open = 0;
    }
    api->log_ex(host, YIA_LOG_INFO, "builtin_ui: overlay -> %s", overlay_name(id));
}


/* ---------- 频谱回调 ---------- */

static void on_spectrum(void* userdata, const float* bars, int bar_count,
                        const float* peaks, float energy)
{
    (void)userdata;
    (void)peaks;
    if (bar_count > 256)
    {
        bar_count = 256;
    }
    if (bars != NULL && bar_count > 0)
    {
        memcpy(SPECTRUM_BARS, bars, (size_t)bar_count * sizeof(float));
    }
    if (peaks != NULL && bar_count > 0)
    {
        memcpy(SPECTRUM_PEAKS, peaks, (size_t)bar_count * sizeof(float));
    }
    SPECTRUM_COUNT = bar_count;
    SPECTRUM_ENERGY = energy;
}

/* ---------- 事件回调 ---------- */

static void on_event(void* userdata, int event, const void* data)
{
    (void)userdata;
    (void)data;
    if (event == YIA_EVENT_CONFIG_RELOAD)
    {
        /* 主题/配置变化：UI 颜色平滑过渡（约 280ms） */
        ui_theme_begin_transition();
    }
}

static void on_metadata(void* userdata, const yia_track_info_t* info)
{
    (void)userdata;
    if (info == NULL)
    {
        return;
    }
    /* 切歌：歌词滚动直接就位（新歌从顶部开始，不跨歌扫过）+ 整体淡入 */
    LYRICS_SCROLL = 0.0f;
    LYRICS_SCROLL_START = 0.0f;
    LYRICS_SCROLL_TARGET = 0.0f;
    LYRICS_SCROLL_T = 1.0f;
    api->log_ex(host, YIA_LOG_INFO, "builtin_ui: 曲目切换 → %s", info->title);
}

static void ensure_list_visible(int row);

/* ASCII 大小写不敏感的子串匹配（UTF-8 其余字节按原样比较），返回字节偏移或 -1 */
static int text_find_ci(const char* haystack, const char* needle)
{
    if (haystack == NULL || needle == NULL || needle[0] == '\0')
    {
        return -1;
    }
    for (int start = 0; haystack[start] != '\0'; start++)
    {
        int h = start;
        int n = 0;
        while (haystack[h] != '\0' && needle[n] != '\0')
        {
            char a = haystack[h];
            char b = needle[n];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) break;
            h++;
            n++;
        }
        if (needle[n] == '\0')
        {
            return start;
        }
    }
    return -1;
}

/* 测试/截图辅助：YIA_UI_QUERY=xxx 启动时预置过滤查询（无键盘焦点也能验证过滤与高亮） */
static const char* ui_test_query(void)
{
    static char value[128];
    static int loaded;
    if (!loaded)
    {
        loaded = 1;
#ifdef _MSC_VER
        char* raw = NULL;
        size_t raw_len = 0;
        if (_dupenv_s(&raw, &raw_len, "YIA_UI_QUERY") == 0 && raw != NULL)
        {
            snprintf(value, sizeof(value), "%s", raw);
            free(raw);
        }
#else
        const char* raw = getenv("YIA_UI_QUERY");
        if (raw != NULL)
        {
            snprintf(value, sizeof(value), "%s", raw);
        }
#endif
    }
    return value;
}

/* ASCII 大小写不敏感的子串匹配（UTF-8 其余字节按原样比较） */
static int text_contains_ci(const char* haystack, const char* needle)
{
    if (needle == NULL || needle[0] == '\0')
    {
        return 1;
    }
    if (haystack == NULL)
    {
        return 0;
    }
    for (const char* start = haystack; *start != '\0'; start++)
    {
        const char* h = start;
        const char* n = needle;
        while (*h != '\0' && *n != '\0')
        {
            char a = *h;
            char b = *n;
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) break;
            h++;
            n++;
        }
        if (*n == '\0')
        {
            return 1;
        }
    }
    return 0;
}

/* 重建搜索匹配（/ 搜索；最多 256 条） */
static void search_rebuild(void)
{
    g_search_match_count = 0;
    g_search_sel = 0;
    if (g_search_query[0] != '\0')
    {
        int tracks = api->get_track_count(host);
        for (int i = 0; i < tracks && g_search_match_count < 256; i++)
        {
            const char* path = api->get_track_path(host, i);
            if (text_contains_ci(path, g_search_query))
            {
                g_search_matches[g_search_match_count++] = i;
            }
        }
    }
    if (g_search_match_count > 0)
    {
        g_list_sel = g_search_matches[0];
        ensure_list_visible(g_list_sel);
    }
    snprintf(g_search_last, sizeof(g_search_last), "%s", g_search_query);
}

/* 让列表键盘选中行保持在可视区（真正的越界钳制在帧末统一做） */
static void ensure_list_visible(int row)
{
    float top = (float)row * UI_ROW_H;
    float view_h = (float)LIST_VISIBLE_ROWS * UI_ROW_H;
    if (top < LIST_SCROLL)
    {
        LIST_SCROLL = top;
    }
    else if (top + UI_ROW_H > LIST_SCROLL + view_h)
    {
        LIST_SCROLL = top + UI_ROW_H - view_h;
    }
}

/* 把某一行滚动到列表垂直中心（Tab / Ctrl+L 共用） */
static void list_scroll_center(int row)
{
    int window_h = 0;
    api->get_window_size(host, NULL, &window_h);
    float visible_rows = ((float)window_h - 84.0f - 96.0f - 64.0f) / UI_ROW_H;
    float max_scroll = (float)LIST_TRACK_COUNT * UI_ROW_H - visible_rows * UI_ROW_H;
    if (max_scroll < 0.0f)
    {
        max_scroll = 0.0f;
    }
    float target = (float)row * UI_ROW_H - (visible_rows * 0.5f - 0.5f) * UI_ROW_H;
    if (target > max_scroll) target = max_scroll;
    if (target < 0.0f) target = 0.0f;
    LIST_SCROLL = target;
}

/* ---------- 迷你模式（F9）：480×160 紧凑窗口，只保留封面/标题/进度 ---------- */
static int g_mini_mode;
static int g_mini_prev_w = 1280;
static int g_mini_prev_h = 800;

static void mini_enter(void)
{
    int w = 0;
    int h = 0;
    api->get_window_size(host, &w, &h);
    if (w > 0 && h > 0)
    {
        g_mini_prev_w = w;
        g_mini_prev_h = h;
    }
    search_context_close();
    overlay_close_all();
    LIST_OPEN = 0;
    g_ctx_open = 0;
    g_mini_mode = 1;
    api->set_window_size(host, 480, 160);
    api->log_ex(host, YIA_LOG_INFO, "builtin_ui: 迷你模式开（480x160）");
}

static void mini_exit(void)
{
    g_mini_mode = 0;
    api->set_window_size(host, g_mini_prev_w, g_mini_prev_h);
    api->log_ex(host, YIA_LOG_INFO, "builtin_ui: 迷你模式关（还原 %dx%d）",
                g_mini_prev_w, g_mini_prev_h);
}

static int on_key(void* userdata, int key, int scancode, int mod, int repeat)
{
    (void)userdata;
    (void)scancode;
    (void)mod;
    (void)repeat;

    /* F9：迷你模式开/关；迷你态下 Esc 也可还原，其余按键交给宿主 */
    if (key == YIA_KEY_F9)
    {
        search_context_close();
        if (g_mini_mode)
        {
            mini_exit();
        }
        else
        {
            mini_enter();
        }
        return 1;
    }
    if (g_mini_mode)
    {
        if (key == YIA_KEY_F11)
        {
            return 1;   /* 迷你模式禁用放大/全屏 */
        }
        if (key == YIA_KEY_ESCAPE)
        {
            mini_exit();
            return 1;
        }
        return 0;
    }

    /* Ctrl+F：列表内过滤（输入即筛选，Enter 播放首项，Esc 清除） */
    if ((mod & 0x00C0) && (key == 'f' || key == 'F') && !g_search_open)
    {
        overlay_close_all();
        LIST_OPEN = 1;
        g_filter_mode = 1;
        g_search_query[0] = '\0';
        g_search_last[0] = '\0';
        g_search_match_count = 0;
        g_search_sel = 0;
        api->begin_text_input(host, g_search_query, (int)sizeof(g_search_query));
        api->log_ex(host, YIA_LOG_INFO, "builtin_ui: 列表过滤开");
        return 1;
    }
    if ((g_filter_mode || g_search_open) &&
        (key == YIA_KEY_F1 || key == YIA_KEY_F3 || key == YIA_KEY_F8))
    {
        search_context_close();
    }
    if (g_filter_mode)
    {
        if (key == YIA_KEY_ESCAPE)
        {
            api->end_text_input(host);
            g_filter_mode = 0;
            g_search_query[0] = '\0';
            g_search_match_count = 0;
            LIST_OPEN = 0;   /* 过滤关闭时一并收起列表，Tab 可重新打开 */
            api->log_ex(host, YIA_LOG_INFO, "builtin_ui: 列表过滤关");
            return 1;
        }
        if (key == YIA_KEY_RETURN || key == YIA_KEY_KP_ENTER)
        {
            if (g_search_match_count > 0 && g_search_sel < g_search_match_count)
            {
                api->load_track(host, g_search_matches[g_search_sel], 1);
            }
            api->end_text_input(host);
            g_filter_mode = 0;
            g_search_query[0] = '\0';
            g_search_match_count = 0;
            return 1;
        }
        if ((key == YIA_KEY_UP || key == YIA_KEY_DOWN) && g_search_match_count > 0)
        {
            int delta = (key == YIA_KEY_UP) ? -1 : 1;
            g_search_sel = (g_search_sel + g_search_match_count + delta) % g_search_match_count;
            g_list_sel = g_search_matches[g_search_sel];
            ensure_list_visible(g_search_sel);
            return 1;
        }
        return 0;
    }

    /* F1：快捷键帮助层（打开时吞掉其它按键，避免误操作） */
    if (key == YIA_KEY_F1)
    {
        if (g_help_open)
        {
            g_help_open = 0;
        }
        else
        {
            overlay_activate(OVERLAY_HELP);
            g_ctx_open = 0;
        }
        return 1;
    }
    if (g_help_open)
    {
        if (key == YIA_KEY_ESCAPE)
        {
            g_help_open = 0;
        }
        return 1;
    }

    /* /：搜索（宿主程序化文本输入；Enter 播放、↑↓ 切换匹配） */
    if (key == '/')
    {
        if (g_search_open)
        {
            api->end_text_input(host);
            g_search_open = 0;
            g_search_query[0] = '\0';
            g_search_match_count = 0;
            LIST_OPEN = 0;   /* Esc/再次按 / 关闭搜索时一并收起列表 */
        }
        else
        {
            if (g_filter_mode)
            {
                api->end_text_input(host);
                g_filter_mode = 0;
                g_search_query[0] = '\0';
                g_search_match_count = 0;
            }
            overlay_activate(OVERLAY_SEARCH);
            g_search_query[0] = '\0';
            g_search_last[0] = '\0';
            g_search_match_count = 0;
            g_search_sel = 0;
            api->begin_text_input(host, g_search_query, (int)sizeof(g_search_query));
        }
        return 1;
    }
    if (g_search_open)
    {
        if (key == YIA_KEY_RETURN || key == YIA_KEY_KP_ENTER)
        {
            if (g_search_match_count > 0 && g_search_sel < g_search_match_count)
            {
                api->load_track(host, g_search_matches[g_search_sel], 1);
            }
            api->end_text_input(host);
            g_search_open = 0;
            return 1;
        }
        if (key == YIA_KEY_UP && g_search_match_count > 0)
        {
            g_search_sel = (g_search_sel + g_search_match_count - 1) % g_search_match_count;
            g_list_sel = g_search_matches[g_search_sel];
            ensure_list_visible(g_list_sel);
            return 1;
        }
        if (key == YIA_KEY_DOWN && g_search_match_count > 0)
        {
            g_search_sel = (g_search_sel + 1) % g_search_match_count;
            g_list_sel = g_search_matches[g_search_sel];
            ensure_list_visible(g_list_sel);
            return 1;
        }
        if (key == YIA_KEY_ESCAPE)
        {
            api->end_text_input(host);
            g_search_open = 0;
            g_search_query[0] = '\0';
            g_search_match_count = 0;
            LIST_OPEN = 0;
            return 1;
        }
        return 0;
    }

    /* F8：歌词面板（↑↓ 选择，Enter 跳到该行时间，Esc 关闭） */
    if (key == YIA_KEY_F8)
    {
        if (g_lyrics_panel_open)
        {
            g_lyrics_panel_open = 0;
        }
        else
        {
            overlay_activate(OVERLAY_LYRICS_PANEL);
            int lyrics_count = api->get_lyrics_line_count(host);
            int current = api->find_lyrics_line(host,
                                                api->get_position(host) + api->get_lyrics_offset(host));
            if (current < 0 || current >= lyrics_count)
            {
                current = 0;
            }
            g_lyrics_sel = (lyrics_count > 0) ? current : 0;
            g_lyrics_panel_scroll = 0.0f;
            api->log_ex(host, YIA_LOG_INFO, "builtin_ui: 歌词面板 -> %d 行", lyrics_count);
        }
        return 1;
    }
    if (g_lyrics_panel_open)
    {
        int lyrics_count = api->get_lyrics_line_count(host);
        if (key == YIA_KEY_ESCAPE)
        {
            g_lyrics_panel_open = 0;
            return 1;
        }
        if (lyrics_count > 0)
        {
            if (key == YIA_KEY_UP)
            {
                g_lyrics_sel--;
            }
            else if (key == YIA_KEY_DOWN)
            {
                g_lyrics_sel++;
            }
            else if (key == YIA_KEY_PAGEUP)
            {
                g_lyrics_sel -= 8;
            }
            else if (key == YIA_KEY_PAGEDOWN)
            {
                g_lyrics_sel += 8;
            }
            else if (key == YIA_KEY_HOME)
            {
                g_lyrics_sel = 0;
            }
            else if (key == YIA_KEY_END)
            {
                g_lyrics_sel = lyrics_count - 1;
            }
            else if (key == YIA_KEY_RETURN || key == YIA_KEY_KP_ENTER)
            {
                double line_time = api->get_lyrics_line_time(host, g_lyrics_sel);
                if (line_time >= 0.0)
                {
                    api->seek(host, line_time - api->get_lyrics_offset(host));
                }
                return 1;
            }
            if (g_lyrics_sel < 0) g_lyrics_sel = 0;
            if (g_lyrics_sel > lyrics_count - 1) g_lyrics_sel = lyrics_count - 1;
            if (key == YIA_KEY_UP || key == YIA_KEY_DOWN || key == YIA_KEY_PAGEUP ||
                key == YIA_KEY_PAGEDOWN)
            {
                return 1;
            }
        }
        return 0;
    }

    /* F3：设置面板（← → 切页） */
    if (key == YIA_KEY_F3)
    {
        g_settings_open = !g_settings_open;
        if (g_settings_open)
        {
            overlay_activate(OVERLAY_SETTINGS);
            g_settings_tab = 0;
        }
        return 1;
    }
    if (g_settings_open)
    {
        if (key == YIA_KEY_ESCAPE)
        {
            g_settings_open = 0;
            return 1;
        }
        /* 外观页：[ / ] 循环主题（与色板点击等价，键盘可达） */
        if (g_settings_tab == 0 && (key == '[' || key == ']'))
        {
            int theme_count = api->get_theme_count(host);
            int current = api->get_theme(host);
            int next = (current + ((key == ']') ? 1 : theme_count - 1)) % theme_count;
            api->set_theme(host, next);
            char toast[96];
            snprintf(toast, sizeof(toast), "%s: %s", api->get_ui_text(host, "theme"),
                     api->get_theme_name(host, next));
            api->toast(host, toast);
            return 1;
        }
        if (key == YIA_KEY_LEFT)
        {
            g_settings_tab = (g_settings_tab + 4) % 5;
            return 1;
        }
        if (key == YIA_KEY_RIGHT)
        {
            g_settings_tab = (g_settings_tab + 1) % 5;
            return 1;
        }
    }

    /* F4：收藏面板（↑↓ 选择，Enter 播放） */
    if (key == YIA_KEY_F4)
    {
        g_fav_open = !g_fav_open;
        if (g_fav_open)
        {
            overlay_activate(OVERLAY_FAVORITES);
            g_fav_sel = 0;
        }
        return 1;
    }
    if (g_fav_open)
    {
        int fav_count = api->get_favorite_count(host);
        if (g_fav_sel < 0)
        {
            g_fav_sel = 0;
        }
        if (g_fav_sel >= fav_count && fav_count > 0)
        {
            g_fav_sel = fav_count - 1;
        }
        if (key == YIA_KEY_ESCAPE)
        {
            g_fav_open = 0;
            return 1;
        }
        if (key == YIA_KEY_UP)
        {
            if (g_fav_sel > 0)
            {
                g_fav_sel--;
            }
            return 1;
        }
        if (key == YIA_KEY_DOWN)
        {
            if (g_fav_sel + 1 < fav_count)
            {
                g_fav_sel++;
            }
            return 1;
        }
        if (key == YIA_KEY_RETURN || key == YIA_KEY_KP_ENTER)
        {
            if (g_fav_sel >= 0 && g_fav_sel < fav_count)
            {
                const char* favorite_path = api->get_favorite_path(host, g_fav_sel);
                if (favorite_path != NULL)
                {
                    int tracks = api->get_track_count(host);
                    for (int i = 0; i < tracks; i++)
                    {
                        const char* track_path = api->get_track_path(host, i);
                        if (track_path != NULL && strcmp(track_path, favorite_path) == 0)
                        {
                            api->load_track(host, i, 1);
                            break;
                        }
                    }
                }
            }
            return 1;
        }
    }

    /* E：均衡器（键盘可达：← → 选段，↑ ↓ 调整，R 重置） */
    if (key == 'e' || key == 'E')
    {
        g_eq_open = !g_eq_open;
        if (g_eq_open)
        {
            overlay_activate(OVERLAY_EQ);
        }
        return 1;
    }
    if (g_eq_open)
    {
        int bands = api->get_eq_band_count(host);
        if (bands <= 0)
        {
            bands = 1;
        }
        if (g_eq_sel < 0 || g_eq_sel >= bands)
        {
            g_eq_sel = 0;
        }
        if (key == YIA_KEY_ESCAPE)
        {
            g_eq_open = 0;
            return 1;
        }
        if (key == YIA_KEY_LEFT)
        {
            g_eq_sel = (g_eq_sel + bands - 1) % bands;
            return 1;
        }
        /* P / Shift+P：循环切换 EQ 预设（宿主内置 5 个，首次运行写入 eq_presets.cfg） */
        if (key == 'p' || key == 'P')
        {
            int count = api->eq_preset_count(host);
            if (count > 0)
            {
                static int preset_sel;
                int step = (mod & 0x0003) ? -1 : 1;
                preset_sel = (preset_sel + step + count) % count;
                const char* name = api->eq_preset_name(host, preset_sel);
                if (name != NULL && api->eq_load_preset(host, name))
                {
                    snprintf(g_eq_preset_label, sizeof(g_eq_preset_label), "%s", name);
                    char toast[128];
                    snprintf(toast, sizeof(toast), "EQ: %s", name);
                    api->toast(host, toast);
                    api->log_ex(host, YIA_LOG_INFO, "builtin_ui: EQ 预设 -> %s", name);
                }
            }
            return 1;
        }
        if (key == YIA_KEY_RIGHT)
        {
            g_eq_sel = (g_eq_sel + 1) % bands;
            return 1;
        }
        if (key == YIA_KEY_UP || key == YIA_KEY_DOWN)
        {
            float gain = api->get_eq_gain(host, g_eq_sel);
            gain += (key == YIA_KEY_UP) ? 1.0f : -1.0f;
            if (gain > 12.0f) gain = 12.0f;
            if (gain < -12.0f) gain = -12.0f;
            api->set_eq_gain(host, g_eq_sel, gain);
            g_eq_preset_label[0] = '\0';
            return 1;
        }
        if (key == 'r' || key == 'R')
        {
            for (int i = 0; i < bands; i++)
            {
                api->set_eq_gain(host, i, 0.0f);
            }
            g_eq_preset_label[0] = '\0';
            return 1;
        }
    }

    /* I：音频信息卡；F2：最近播放（非模态，播放键继续有效） */
    if (key == YIA_KEY_I || key == 'I')
    {
        if (g_info_open)
        {
            g_info_open = 0;
        }
        else
        {
            overlay_activate(OVERLAY_INFO);
        }
        return 1;
    }
    if (key == YIA_KEY_F2)
    {
        if (g_history_open)
        {
            g_history_open = 0;
        }
        else
        {
            overlay_activate(OVERLAY_HISTORY);
            g_history_sel = 0;
        }
        return 1;
    }
    /* 最近播放：↑↓ 选择，Enter 播放（按路径匹配播放列表索引） */
    if (g_history_open)
    {
        yia_play_entry_t entries[8];
        int count = api->get_play_history(host, entries, 8);
        if (count > 0)
        {
            if (key == YIA_KEY_UP)
            {
                g_history_sel = (g_history_sel + count - 1) % count;
                return 1;
            }
            if (key == YIA_KEY_DOWN)
            {
                g_history_sel = (g_history_sel + 1) % count;
                return 1;
            }
            if (key == YIA_KEY_HOME)
            {
                g_history_sel = 0;
                return 1;
            }
            if (key == YIA_KEY_END)
            {
                g_history_sel = count - 1;
                return 1;
            }
            if (key == YIA_KEY_RETURN || key == YIA_KEY_KP_ENTER)
            {
                int tracks = api->get_track_count(host);
                for (int i = 0; i < tracks; i++)
                {
                    const char* path = api->get_track_path(host, i);
                    if (path != NULL && strcmp(path, entries[g_history_sel].path) == 0)
                    {
                        api->load_track(host, i, 1);
                        api->log_ex(host, YIA_LOG_INFO,
                                    "builtin_ui: 最近播放 -> 第 %d 首", i + 1);
                        g_history_open = 0;
                        return 1;
                    }
                }
                api->toast(host, api->get_ui_text(host, "history_not_in_list"));
                return 1;
            }
        }
    }
    if (key == YIA_KEY_ESCAPE && (g_info_open || g_history_open))
    {
        g_info_open = 0;
        g_history_open = 0;
        return 1;
    }

    if (key == YIA_KEY_TAB || key == 9)
    {
        /* 列表是侧栏：切换时显式关闭所有浮层，避免“浮层被列表隐式隐藏” */
        overlay_close_all();
        g_press_row = -1;
        g_drag_active = 0;
        g_drag_target = -1;
        multi_clear();
        LIST_OPEN = !LIST_OPEN;
        g_ctx_open = 0;
        if (LIST_OPEN)
        {
            /* 自动滚动到正在播放的曲目（居中显示） */
            int current = api->get_current_index(host);
            list_scroll_center(current);
            g_list_sel = current;
        }
        else
        {
            g_list_sel = -1;
        }
        LIST_HOVER = -1;
        return 1;
    }

    /* Ctrl+L：打开列表并定位到正在播放的曲目 */
    if ((mod & 0x00C0) && (key == 'l' || key == 'L'))
    {
        int current = api->get_current_index(host);
        LIST_OPEN = 1;
        g_list_sel = current;
        list_scroll_center(current);
        api->log_ex(host, YIA_LOG_INFO, "builtin_ui: 定位当前曲目 %d", current + 1);
        return 1;
    }

    /* 列表键盘导航：↑↓ / PgUp PgDn / Home End / Enter 播放；Ctrl+↑↓ 移动选中行（过滤态禁用移动） */
    int nav_count = list_row_count();
    if (LIST_OPEN && nav_count > 0)
    {
        int current = api->get_current_index(host);
        int sel = g_list_sel >= 0 ? g_list_sel : (g_filter_mode ? 0 : current);
        int handled = 1;

        /* X：勾选/取消当前行并下移（无需修饰键，纯键盘可测） */
        if ((key == 'x' || key == 'X') && !g_filter_mode && sel >= 0 && sel < nav_count)
        {
            if (sel < LIST_MULTI_MAX)
            {
                g_multi_sel[sel] = (unsigned char)!g_multi_sel[sel];
            }
            g_multi_count = 0;
            for (int i = 0; i < nav_count && i < LIST_MULTI_MAX; i++)
            {
                if (g_multi_sel[i]) g_multi_count++;
            }
            g_multi_active = g_multi_count > 0;
            sel++;
            if (sel >= nav_count) sel = nav_count - 1;
            g_list_sel = sel;
            ensure_list_visible(sel);
            api->log_ex(host, YIA_LOG_INFO, "builtin_ui: 勾选 %d 首", g_multi_count);
            return 1;
        }

        /* Shift+↑↓ 范围选择 / Ctrl+A 全选 / Delete 移除选中（过滤态禁用） */
        if ((mod & 0x0003) && !g_filter_mode &&
            (key == YIA_KEY_UP || key == YIA_KEY_DOWN))
        {
            if (!g_multi_active)
            {
                g_multi_anchor = sel;
            }
            sel += (key == YIA_KEY_DOWN ? 1 : -1);
            if (sel < 0) sel = 0;
            if (sel >= nav_count) sel = nav_count - 1;
            int lo = g_multi_anchor < sel ? g_multi_anchor : sel;
            int hi = g_multi_anchor > sel ? g_multi_anchor : sel;
            for (int i = lo; i <= hi && i < LIST_MULTI_MAX; i++)
            {
                g_multi_sel[i] = 1;
            }
            g_multi_count = 0;
            for (int i = 0; i < nav_count && i < LIST_MULTI_MAX; i++)
            {
                if (g_multi_sel[i]) g_multi_count++;
            }
            g_multi_active = g_multi_count > 0;
            g_list_sel = sel;
            ensure_list_visible(sel);
            return 1;
        }
        if ((mod & 0x00C0) && !g_filter_mode && (key == 'a' || key == 'A'))
        {
            memset(g_multi_sel, 0, sizeof(g_multi_sel));
            for (int i = 0; i < nav_count && i < LIST_MULTI_MAX; i++)
            {
                g_multi_sel[i] = 1;
            }
            g_multi_count = (nav_count < LIST_MULTI_MAX) ? nav_count : LIST_MULTI_MAX;
            g_multi_active = 1;
            g_multi_anchor = 0;
            g_list_sel = nav_count - 1;
            ensure_list_visible(g_list_sel);
            api->log_ex(host, YIA_LOG_INFO, "builtin_ui: 全选 %d 首", nav_count);
            return 1;
        }
        if (key == YIA_KEY_DELETE && g_multi_active && !g_filter_mode)
        {
            int removed = 0;
            for (int i = nav_count - 1; i >= 0; i--)
            {
                if (i < LIST_MULTI_MAX && g_multi_sel[i])
                {
                    api->queue_remove(host, i);
                    removed++;
                }
            }
            multi_clear();
            int remaining = nav_count - removed;
            g_list_sel = remaining > 0 ? (sel < remaining ? sel : remaining - 1) : -1;
            ensure_list_visible(g_list_sel >= 0 ? g_list_sel : 0);
            api->log_ex(host, YIA_LOG_INFO, "builtin_ui: 移除选中 %d 首", removed);
            return 1;
        }

        if ((mod & 0x00C0) && !g_filter_mode &&
            (key == YIA_KEY_UP || key == YIA_KEY_DOWN))
        {
            int to = sel + (key == YIA_KEY_DOWN ? 1 : -1);
            if (sel >= 0 && sel < nav_count && to >= 0 && to < nav_count)
            {
                api->queue_move(host, sel, to);
                g_list_sel = to;
                api->log_ex(host, YIA_LOG_INFO, "builtin_ui: 移动 %d -> %d", sel + 1, to + 1);
            }
            return 1;
        }

        if (key == YIA_KEY_UP)
        {
            sel--;
        }
        else if (key == YIA_KEY_DOWN)
        {
            sel++;
        }
        else if (key == YIA_KEY_PAGEUP)
        {
            sel -= LIST_VISIBLE_ROWS;
        }
        else if (key == YIA_KEY_PAGEDOWN)
        {
            sel += LIST_VISIBLE_ROWS;
        }
        else if (key == YIA_KEY_HOME)
        {
            sel = 0;
        }
        else if (key == YIA_KEY_END)
        {
            sel = nav_count - 1;
        }
        else if (key == YIA_KEY_RETURN || key == YIA_KEY_KP_ENTER)
        {
            if (sel >= 0 && sel < nav_count)
            {
                int track = list_row_track(sel);
                if (track >= 0)
                {
                    api->load_track(host, track, 1);
                }
            }
            return 1;
        }
        else
        {
            handled = 0;
        }

        if (handled)
        {
            if (sel < 0)
            {
                sel = 0;
            }
            if (sel >= nav_count)
            {
                sel = nav_count - 1;
            }
            g_list_sel = sel;
            g_ctx_open = 0;
            ensure_list_visible(sel);
            return 1;
        }
    }

    if (key == YIA_KEY_ESCAPE && g_multi_active)
    {
        multi_clear();
        return 1;
    }
    if (key == YIA_KEY_ESCAPE && g_ctx_open)
    {
        g_ctx_open = 0;      /* 先关右键菜单，再关列表 */
        return 1;
    }
    if (key == YIA_KEY_ESCAPE && LIST_OPEN)
    {
        LIST_OPEN = 0;
        g_list_sel = -1;
        return 1;
    }
    if (key >= '1' && key <= '4')
    {
        int styles[4] = { 0, 1, 2, 3 };
        api->set_visual_style(host, styles[key - '1']);
        return 1;
    }
    return 0;
}

/* ---------- 帧快照（Frame Snapshot Pattern） ----------
   宿主按"频谱→背景→绘制"顺序回调；本插件所有"每帧输入状态"集中到单一快照，
   以 GetTickCount64 单调时钟为帧标识惰性刷新：每帧第一次访问才跨 DLL 拉取，
   之后所有路径复用（每帧恰好一次）。用单调时钟而非播放位置 now（GetTickCount64 每帧必变）：暂停时
   now 不变会导致快照不刷新（点击/悬停/几何失效），单调时钟每帧必变。
   既消除分散的全局可变状态，也保证任何入口（含先于 on_draw 的频谱/背景）
   首次访问即拿到真实值——不会读到 0 尺寸。 */
typedef struct ui_frame_s
{
    double now;             /* 当前播放位置（节流时钟，如拖动 seek 节流） */
    int    win_w, win_h;    /* 窗口尺寸 */
    float  mouse_x, mouse_y;
    float  mouse_wheel;
    int    mouse_inside;
    int    mouse_left;
    int    mouse_pressed;
    int    mouse_released;
} ui_frame_t;

static ui_frame_t g_frame;
static unsigned long long g_frame_seq;        /* on_draw 帧序号（update_frame_common 帧首递增） */
static unsigned long long g_frame_seq_snap;   /* 已执行快照的帧序号 */

static const ui_frame_t* ui_frame(void)
{
    /* 快照以帧序号为刷新标识：每帧恰好刷新一次，帧内所有访问复用同一快照。
       不能用 QPC/tick：微秒粒度在同一帧内（~4ms）也变化，导致帧内第二次访问
       再次刷新 -> 宿主"读后清零"的 wheel/mouse 边沿被二次读取成 0（滚轮失效）。
       帧序号语义：每次 on_draw 帧 +1，暂停/跳帧时快照保持旧值（无渲染无需刷新）。 */
    if (g_frame_seq != g_frame_seq_snap)
    {
        g_frame_seq_snap = g_frame_seq;
        api->get_window_size(host, &g_frame.win_w, &g_frame.win_h);
        api->get_mouse_state(host, &g_frame.mouse_x, &g_frame.mouse_y, &g_frame.mouse_inside);
        g_frame.mouse_left = api->get_mouse_left(host);
        g_frame.mouse_pressed = api->get_mouse_pressed(host);
        g_frame.mouse_released = api->get_mouse_released(host);
        g_frame.mouse_wheel = api->get_mouse_wheel(host);
        g_frame.now = api->get_position(host);   /* 播放位置：与输入态同一刷新点 */
    }
    return &g_frame;
}

/* 快照访问器：让既有代码保持可读，同时所有访问都走单一刷新点 */
#define NOW          (ui_frame()->now)
#define WIN_W        (ui_frame()->win_w)
#define WIN_H        (ui_frame()->win_h)
#define MOUSE_X      (ui_frame()->mouse_x)
#define MOUSE_Y      (ui_frame()->mouse_y)
#define MOUSE_WHEEL  (ui_frame()->mouse_wheel)
#define MOUSE_INSIDE (ui_frame()->mouse_inside)
#define MOUSE_LEFT   (ui_frame()->mouse_left)
#define MOUSE_PRESSED   (ui_frame()->mouse_pressed)
#define MOUSE_RELEASED  (ui_frame()->mouse_released)

/* ---------- 播放栏组件（Component：几何 + 交互 + 标签缓存内聚） ---------- */
typedef struct play_bar_s
{
    float x, y, w;           /* 几何 */
    int   dragging;
    float drag_ratio;
    unsigned long long last_drag_seek;  /* 拖动 seek 节流时钟（GetTickCount64 ms，非播放位置） */
    char  time_text[16];     /* 时间文本缓存（字符串变化才重测） */
    float time_text_w;
    float time_text_scale;
    char  mode_label[24];    /* 播放模式标签缓存 */
    float mode_label_w;
    float mode_label_scale;
    int   mode_cached;
} play_bar_t;

static play_bar_t g_pbar;

#define PBAR_X            (g_pbar.x)
#define PBAR_Y            (g_pbar.y)
#define PBAR_W            (g_pbar.w)
#define PBAR_DRAGGING     (g_pbar.dragging)
#define PBAR_DRAG_RATIO   (g_pbar.drag_ratio)
#define PBAR_LAST_DRAG_SEEK (g_pbar.last_drag_seek)
#define PBAR_TIME_TEXT    (g_pbar.time_text)
#define PBAR_TIME_TEXT_W  (g_pbar.time_text_w)
#define PBAR_TIME_TEXT_SCALE (g_pbar.time_text_scale)
#define PBAR_MODE_LABEL   (g_pbar.mode_label)
#define PBAR_MODE_LABEL_W (g_pbar.mode_label_w)
#define PBAR_MODE_LABEL_SCALE (g_pbar.mode_label_scale)
#define PBAR_MODE_CACHED  (g_pbar.mode_cached)

/* ---------- 布局与状态快照 ---------- */
static void update_progress_geometry(void)
{
    PBAR_W = g_layout.bar_w;
    PBAR_X = g_layout.bar_x;
    PBAR_Y = g_layout.bar_y;
}

static double display_position(void)
{
    if (PBAR_DRAGGING)
    {
        double duration = api->get_duration(host);
        if (duration > 0.0)
        {
            return PBAR_DRAG_RATIO * duration;
        }
    }
    return api->get_position(host);
}

static float display_ratio(void)
{
    double duration = api->get_duration(host);
    if (duration <= 0.0)
    {
        return 0.0f;
    }
    double position = display_position();
    float ratio = (float)(position / duration);
    if (ratio < 0.0f) ratio = 0.0f;
    if (ratio > 1.0f) ratio = 1.0f;
    return ratio;
}

/* ---------- 鼠标交互（立即模式；输入状态见 ui_frame_t 快照） ---------- */

static int point_in(float x, float y, float w, float h)
{
    return MOUSE_INSIDE && MOUSE_X >= x && MOUSE_X <= x + w && MOUSE_Y >= y && MOUSE_Y <= y + h;
}

/* 播放模式：顺序 / 随机 / 单曲循环（三态循环切换；不循环视为顺序） */
static const char* loop_mode_label(int mode)
{
    switch (mode)
    {
    case 3: return api->get_ui_text(host, "loop_random");
    case 2: return api->get_ui_text(host, "loop_one");
    default: return api->get_ui_text(host, "loop_all");
    }
}

static void handle_progress_interaction(float alpha)
{
    (void)alpha;
    /* 浮层打开时禁止底层进度条响应，避免“点面板却 seek”的穿透 */
    if (any_overlay_open())
    {
        PBAR_DRAGGING = 0;
        api->set_progress_dragging(host, 0);
        return;
    }
    float track_y = PBAR_Y - 3.0f;
    int hover = point_in(PBAR_X, track_y - 14.0f, PBAR_W, 28.0f);

    if (MOUSE_PRESSED && hover)
    {
        PBAR_DRAGGING = 1;
        PBAR_DRAG_RATIO = (MOUSE_X - PBAR_X) / PBAR_W;
        if (PBAR_DRAG_RATIO < 0.0f) PBAR_DRAG_RATIO = 0.0f;
        if (PBAR_DRAG_RATIO > 1.0f) PBAR_DRAG_RATIO = 1.0f;
        api->set_progress_dragging(host, 1);
        api->seek(host, PBAR_DRAG_RATIO * api->get_duration(host));
        PBAR_LAST_DRAG_SEEK = yia_tick64();
    }
    else if (PBAR_DRAGGING && MOUSE_LEFT)
    {
        PBAR_DRAG_RATIO = (MOUSE_X - PBAR_X) / PBAR_W;
        if (PBAR_DRAG_RATIO < 0.0f) PBAR_DRAG_RATIO = 0.0f;
        if (PBAR_DRAG_RATIO > 1.0f) PBAR_DRAG_RATIO = 1.0f;
        if (yia_tick64() - PBAR_LAST_DRAG_SEEK > 150)
        {
            api->seek(host, PBAR_DRAG_RATIO * api->get_duration(host));
            PBAR_LAST_DRAG_SEEK = yia_tick64();
        }
    }
    else if (PBAR_DRAGGING && MOUSE_RELEASED)
    {
        api->seek(host, PBAR_DRAG_RATIO * api->get_duration(host));
        PBAR_DRAGGING = 0;
        api->set_progress_dragging(host, 0);
    }
}

/* ---------- 底部进度线 + 时间 + 状态 ---------- */

/* 居中文本；超宽时跑马灯（左右往返滚动），配合两侧渐隐遮罩效果 */
static void draw_centered_text_api(const char* text, float center_x, float y,
                                   float size, const float color[4], float max_width)
{
    float width = api->measure_text(host, text, size);
    float shadow_offset = 1.5f * UI_SCALE;

    if (width <= max_width)
    {
        float x = center_x - width * 0.5f;
        api->draw_text_shadow(host, x, y, text, size, color, shadow_offset);
        return;
    }

    /* 跑马灯：8 秒一个往返周期，端点停留；相位用单调时钟（暂停时也滚动） */
    float overflow = width - max_width;
    double t = (double)(yia_tick64() % 8000) / 8000.0 * (2.0 * 3.14159265358979);
    float phase = (sinf((float)t) + 1.0f) * 0.5f;   /* 0..1 平滑往返 */
    float offset_x = center_x - max_width * 0.5f - overflow * phase;

    /* 渐隐遮罩：两侧各 48px 用低透明度覆盖（近似渐隐） */
    float x = offset_x;
    (void)WIN_H;

    api->draw_text_shadow(host, x, y, text, size, color, shadow_offset);

    float edge[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_SCRIM, 0.85f, edge);
    float mask_w = g_layout.mask_w;
    api->draw_quad(host, center_x - max_width * 0.5f - 2.0f, y - 4.0f * UI_SCALE, mask_w, size + 8.0f * UI_SCALE, edge);
    api->draw_quad(host, center_x + max_width * 0.5f - mask_w + 2.0f, y - 4.0f * UI_SCALE, mask_w, size + 8.0f * UI_SCALE, edge);
}

/* ---------- 底部栏（拆分为职责单一的子绘制；几何/缓存经 play_bar_t 组件宏） ---------- */

/* 曲目标题与艺术家（跑马灯居中；列表面板打开时由调用方跳过） */
static void draw_track_header(const yia_track_info_t* track)
{
    float center_x = (float)WIN_W * 0.5f;
    float title_rgba[4];
    ui_theme_copy_alpha(title_rgba, api->get_theme_color(host, YIA_THEME_COLOR_TEXT), 1.00f);
    float sub_rgba[4];
    ui_theme_copy_alpha(sub_rgba, api->get_theme_color(host, YIA_THEME_COLOR_DIM), 0.85f);
    char subtitle[512];

    /* 歌名与副标题几何来自布局令牌（ui_layout_t） */
    draw_centered_text_api(track->title, center_x, g_layout.title_y,
                           g_layout.title_size, title_rgba, PBAR_W);
    if (track->artist[0] != '\0' && track->album[0] != '\0')
    {
        snprintf(subtitle, sizeof(subtitle), "%s · %s", track->artist, track->album);
    }
    else
    {
        snprintf(subtitle, sizeof(subtitle), "%s", track->artist);
    }
    if (subtitle[0] != '\0')
    {
        /* 副标题同步下移，保持与歌名的间距比例 */
        draw_centered_text_api(subtitle, center_x, g_layout.subtitle_y,
                               g_layout.subtitle_size, sub_rgba, PBAR_W);
    }
}

/* 进度轨道：背景 + A-B 区间 + 填充 + 拇指 */
static void draw_progress_track(void)
{
    float ratio = display_ratio();
    float track_h = 3.0f * UI_SCALE;
    float track_y = PBAR_Y - track_h * 0.5f;
    float fill_w = PBAR_W * ratio;

    float track_bg[4];
    ui_theme_copy_alpha(track_bg, api->get_theme_color(host, YIA_THEME_COLOR_PANEL), 0.12f);
    api->draw_rounded_rect(host, PBAR_X, track_y, PBAR_W, track_h, track_h * 0.5f, track_bg);

    if (api->get_ab_active(host))
    {
        double ab_start = api->get_ab_start(host);
        double ab_end = api->get_ab_end(host);
        double duration = api->get_duration(host);
        if (ab_end > ab_start && duration > 0.0)
        {
            float region_x = PBAR_X + PBAR_W * (float)(ab_start / duration);
            float region_w = PBAR_W * (float)((ab_end - ab_start) / duration);
            float region[4];
    ui_theme_copy_alpha(region, api->get_theme_color(host, YIA_THEME_COLOR_ACCENT), 0.40f);
            api->draw_rounded_rect(host, region_x, track_y - 2.0f * UI_SCALE,
                                   region_w, track_h + 4.0f * UI_SCALE,
                                   (track_h + 4.0f * UI_SCALE) * 0.5f, region);
        }
    }

    if (fill_w > 1.0f)
    {
        float fill[4];
    ui_theme_copy_alpha(fill, api->get_theme_color(host, YIA_THEME_COLOR_ACCENT), 0.95f);
        api->draw_rounded_rect(host, PBAR_X, track_y, fill_w, track_h, track_h * 0.5f, fill);

        /* 已播段末端高光：让进度“头”更清晰 */
        float head_w = 18.0f * UI_SCALE;
        if (head_w > fill_w) head_w = fill_w;
        float head[4];
        ui_theme_copy_alpha(head, api->get_theme_color(host, YIA_THEME_COLOR_TEXT), 0.55f);
        api->draw_rounded_rect(host, PBAR_X + fill_w - head_w, track_y,
                               head_w, track_h, track_h * 0.5f, head);
    }

    /* 拇指：外发光 + accent 环 + 白色核心 */
    float thumb_radius = (BAR_HOVERED || PBAR_DRAGGING) ? 7.5f : 5.0f;
    float thumb_glow[4];
    ui_theme_copy_alpha(thumb_glow, api->get_theme_color(host, YIA_THEME_COLOR_ACCENT), 0.35f);
    float thumb_ring[4];
    ui_theme_copy_alpha(thumb_ring, api->get_theme_color(host, YIA_THEME_COLOR_ACCENT), 1.00f);
    float thumb[4];
    ui_theme_copy_alpha(thumb, api->get_theme_color(host, YIA_THEME_COLOR_TEXT), 1.00f);
    api->draw_circle(host, PBAR_X + fill_w, PBAR_Y, thumb_radius + 5.0f, thumb_glow);
    api->draw_circle(host, PBAR_X + fill_w, PBAR_Y, thumb_radius, thumb_ring);
    api->draw_circle(host, PBAR_X + fill_w, PBAR_Y, thumb_radius * 0.55f, thumb);
}

/* 两端时间 + 播放模式标签（字符串/缩放变化才重测，缓存内聚于 play_bar_t） */
static void draw_time_and_mode(void)
{
    float time_rgba[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.88f, time_rgba);
    float total_rgba[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.70f, total_rgba);
    float time_size = 13.0f * UI_SCALE;
    float time_gap = 14.0f * UI_SCALE;
    const char* current_text;
    if (api->get_duration(host) <= 0.0)
    {
        current_text = api->get_ui_text(host, "live");   /* 网络直播流：时长未知 */
    }
    else
    {
        current_text = api->format_time(host, display_position());
    }
    if (strcmp(current_text, PBAR_TIME_TEXT) != 0 ||
        PBAR_TIME_TEXT_SCALE != UI_SCALE)
    {
        snprintf(PBAR_TIME_TEXT, sizeof(PBAR_TIME_TEXT), "%s", current_text);
        PBAR_TIME_TEXT_W = api->measure_text(host, PBAR_TIME_TEXT, time_size);
        PBAR_TIME_TEXT_SCALE = UI_SCALE;
    }
    float current_w = PBAR_TIME_TEXT_W;

    /* 播放模式（进度条左端外侧，纯显示；L 键切换）——标签宽度缓存 */
    float mode_size = 12.0f * UI_SCALE;
    int loop_mode_now = api->get_loop_mode(host);
    if (loop_mode_now != PBAR_MODE_CACHED || PBAR_MODE_LABEL_SCALE != UI_SCALE)
    {
        PBAR_MODE_CACHED = loop_mode_now;
        PBAR_MODE_LABEL_SCALE = UI_SCALE;
        snprintf(PBAR_MODE_LABEL, sizeof(PBAR_MODE_LABEL), "%s",
                 loop_mode_label(loop_mode_now));
        PBAR_MODE_LABEL_W = api->measure_text(host, PBAR_MODE_LABEL, mode_size);
    }
    float mode_x = PBAR_X - time_gap - current_w - 10.0f * UI_SCALE - PBAR_MODE_LABEL_W;
    if (mode_x < 14.0f * UI_SCALE) mode_x = 14.0f * UI_SCALE;
    float pill_h = mode_size + 8.0f * UI_SCALE;
    float pill_bg[4];
    ui_theme_copy_alpha(pill_bg, api->get_theme_color(host, YIA_THEME_COLOR_PANEL), 0.22f);
    api->draw_rounded_rect(host, mode_x - 8.0f * UI_SCALE, PBAR_Y - pill_h * 0.5f,
                           PBAR_MODE_LABEL_W + 16.0f * UI_SCALE, pill_h,
                           pill_h * 0.5f, pill_bg);
    float mode_fg[4];
    ui_theme_copy_alpha(mode_fg, api->get_theme_color(host, YIA_THEME_COLOR_DIM), 0.95f);
    api->draw_text(host, mode_x, PBAR_Y - mode_size * 0.55f,
                   PBAR_MODE_LABEL, mode_size, mode_fg);

    api->draw_text(host, PBAR_X - time_gap - current_w, PBAR_Y - time_size * 0.55f,
                   PBAR_TIME_TEXT, time_size, time_rgba);
    const char* total_text = api->format_time(host, api->get_duration(host));
    api->draw_text(host, PBAR_X + PBAR_W + time_gap, PBAR_Y - time_size * 0.55f,
                   total_text, time_size, total_rgba);
}

/* A-B / 睡眠状态（总时长下方堆叠） */
static void draw_status_labels(void)
{
    float time_size = 13.0f * UI_SCALE;
    float time_gap = 14.0f * UI_SCALE;
    float status_y = PBAR_Y + 6.0f * UI_SCALE;
    if (api->get_ab_active(host))
    {
        double ab_start = api->get_ab_start(host);
        double ab_end = api->get_ab_end(host);
        char ab_text[64];
        if (ab_end > ab_start)
        {
            snprintf(ab_text, sizeof(ab_text), api->get_ui_text(host, "ab_range"),
                     api->format_time(host, ab_start), api->format_time(host, ab_end));
        }
        else
        {
            snprintf(ab_text, sizeof(ab_text), api->get_ui_text(host, "ab_point"),
                     api->format_time(host, ab_start));
        }
        float ab_rgba[4];
    ui_theme_copy_alpha(ab_rgba, api->get_theme_color(host, YIA_THEME_COLOR_ACCENT), 0.90f);
        api->draw_text(host, PBAR_X + PBAR_W + time_gap, status_y, ab_text, time_size, ab_rgba);
        status_y += 16.0f * UI_SCALE;
    }
    if (api->get_sleep_minutes(host) > 0)
    {
        double remain = api->get_sleep_deadline(host) - NOW;
        if (remain < 0.0)
        {
            remain = 0.0;
        }
        char sleep_text[64];
        snprintf(sleep_text, sizeof(sleep_text), api->get_ui_text(host, "sleep_remaining"),
                 (int)(remain / 60.0), ((int)remain) % 60);
        float sleep_rgba[4];
    ui_theme_copy_alpha(sleep_rgba, api->get_theme_color(host, YIA_THEME_COLOR_DIM), 0.90f);
        api->draw_text(host, PBAR_X + PBAR_W + time_gap, status_y, sleep_text, time_size, sleep_rgba);
    }
}

/* 底部压暗：从频谱基线往下渐隐，只压空区与底栏，不压条形本身 */
static void draw_bottom_scrim(void)
{
    float c[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_SCRIM, 1.0f, c);
    float top[4] = { c[0], c[1], c[2], 0.0f };
    float bottom[4] = { c[0], c[1], c[2], 0.72f };
    float top_y = g_layout.bars_baseline;
    float scrim_h = (float)g_layout.height - top_y;
    api->draw_gradient_quad(host, 0.0f, top_y,
                            (float)g_layout.width, scrim_h, top, bottom);
}

static void draw_bottom_bar(const yia_track_info_t* track)
{
    ui_debug_rect(api, host, PBAR_X, PBAR_Y - 24.0f * UI_SCALE, PBAR_W, 48.0f * UI_SCALE, "progress");
    if (track != NULL && !LIST_OPEN)
    {
        draw_track_header(track);
    }
    draw_progress_track();
    draw_time_and_mode();
    draw_status_labels();

    /* 快捷键提示（左下） */
    float hint_rgba[4];
    ui_theme_copy_alpha(hint_rgba, api->get_theme_color(host, YIA_THEME_COLOR_DIM), 0.74f);
    api->draw_text(host, g_layout.hint_x, g_layout.hint_y,
                   api->get_ui_text(host, "hint_bar"),
                   g_layout.hint_size, hint_rgba);
}

/* ---------- 频谱视觉（四种） ---------- */

static void draw_spectrum_bars(double time_seconds)
{
    float region_x = g_layout.spectrum_x;
    float region_w = g_layout.spectrum_w;
    float baseline = g_layout.bars_baseline;
    float max_height = g_layout.bars_max_h;
    float slot = region_w / (float)SPECTRUM_COUNT;
    float bar_width = slot * 0.62f;
    float inset = (slot - bar_width) * 0.5f;

    for (int i = 0; i < SPECTRUM_COUNT; i++)
    {
        float value = SPECTRUM_BARS[i];
        if (value > 1.0f) value = 1.0f;
        float height = powf(value, 0.72f) * max_height;
        if (height < 2.0f)
        {
            height = 3.0f + 2.0f * (0.5f + 0.5f * sinf((float)time_seconds * 1.4f + (float)i * 0.35f));
        }

        float x = region_x + slot * (float)i + inset;
        float t = (float)i / (float)(SPECTRUM_COUNT > 1 ? SPECTRUM_COUNT - 1 : 1);

        float glow[4];
        ui_theme_ramp(api, host, t, 0.10f * (value * 1.5f > 1.0f ? 1.0f : value * 1.5f), glow);
        api->draw_gradient_quad(host, x - inset * 2.0f, baseline - height * 1.06f,
                                bar_width + inset * 4.0f, height * 1.06f, glow, glow);

        float top[4], bottom[4];
        ui_theme_ramp(api, host, t, 1.0f, top);
        ui_theme_copy_alpha(bottom, top, 0.28f);
        api->draw_gradient_quad(host, x, baseline - height, bar_width, height, top, bottom);

        float cap[4];
        ui_theme_color(api, host, YIA_THEME_COLOR_TEXT,
                       0.85f * (value * 1.5f > 1.0f ? 1.0f : value * 1.5f), cap);
        api->draw_quad(host, x, baseline - height - 3.0f, bar_width, 3.0f, cap);

        if (SPECTRUM_PEAKS != NULL)
        {
            float peak_value = SPECTRUM_PEAKS[i];
            if (peak_value > 1.0f) peak_value = 1.0f;
            float peak_height = powf(peak_value, 0.72f) * max_height;
            float gap = peak_height - height;
            /* 只画贴近条顶的峰值；离得太远说明是尚未衰减完的旧值，画出来像漂浮碎片 */
            if (gap > 4.0f && gap < 44.0f * UI_SCALE)
            {
                float ghost[4];
                ui_theme_ramp(api, host, t, 0.10f, ghost);
                api->draw_quad(host, x + bar_width * 0.5f - 0.5f * UI_SCALE,
                               baseline - peak_height, 1.0f * UI_SCALE, gap, ghost);

                float peak_color[4];
                ui_theme_ramp(api, host, t, 0.45f, peak_color);
                api->draw_quad(host, x, baseline - peak_height - 2.0f * UI_SCALE,
                               bar_width, 2.0f * UI_SCALE, peak_color);
            }
        }
    }
}

static void draw_spectrum_comet(double time_seconds)
{
    float region_x = g_layout.spectrum_x;
    float region_w = g_layout.spectrum_w;
    float baseline = g_layout.comet_baseline;
    float max_height = g_layout.comet_max_h;
    float tip_y = baseline + 8.0f;
    float slot = region_w / (float)SPECTRUM_COUNT;

    for (int i = 0; i < SPECTRUM_COUNT; i++)
    {
        float value = SPECTRUM_BARS[i];
        if (value > 1.0f) value = 1.0f;
        float ease = powf(value, 0.68f);

        float center_x = region_x + slot * ((float)i + 0.5f);
        float head_y = baseline - (34.0f + ease * max_height);
        head_y += sinf((float)time_seconds * 1.2f + (float)i * 0.45f) * 3.0f;

        float phase = (float)(time_seconds * 0.06) + (float)i * 0.021f + ease * 0.22f;
        phase -= floorf(phase);
        float comet[4];
        ui_theme_ramp(api, host, phase, 1.0f, comet);   /* accent <-> accent2 循环 */

        float head_radius = 3.5f + 7.5f * ease;
        float tail_width = 5.0f + 7.0f * ease;

        float tail_top[4] = { comet[0], comet[1], comet[2], (0.45f + 0.45f * ease) };
        float tail_tip[4] = { comet[0], comet[1], comet[2], 0.0f };
        api->draw_colored_triangle(host,
                                   center_x - tail_width * 0.5f, head_y, tail_top,
                                   center_x + tail_width * 0.5f, head_y, tail_top,
                                   center_x + 1.2f, tip_y, tail_tip);
        api->draw_colored_triangle(host,
                                   center_x - tail_width * 0.5f, head_y, tail_top,
                                   center_x + 1.2f, tip_y, tail_tip,
                                   center_x - 1.2f, tip_y, tail_tip);

        float halo[4] = { comet[0], comet[1], comet[2], 0.06f + 0.22f * ease };
        api->draw_circle(host, center_x, head_y, head_radius * 2.6f, halo);
        api->draw_circle(host, center_x, head_y, head_radius, comet);

        float highlight[4];
        ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.55f + 0.45f * ease, highlight);
        api->draw_circle(host, center_x - head_radius * 0.28f, head_y - head_radius * 0.28f,
                         head_radius * 0.42f, highlight);
    }
}

static void draw_waveform(void)
{
    float samples[512];
    int count = api->get_waveform(host, samples, 512);
    float region_x = g_layout.spectrum_x;
    float region_w = g_layout.spectrum_w;
    float center_y = g_layout.wave_center;
    float amplitude = g_layout.wave_amp;

    if (count < 8)
    {
        float line[4];
    ui_theme_copy_alpha(line, api->get_theme_color(host, YIA_THEME_COLOR_DIVIDER), 0.25f);
        api->draw_quad(host, (float)g_layout.width * 0.12f, center_y - 1.0f,
                       (float)g_layout.width * 0.76f, 2.0f, line);
        return;
    }

    const float thickness = 2.4f;
    for (int i = 0; i + 1 < count; i++)
    {
        float t0 = (float)i / (float)(count - 1);
        float t1 = (float)(i + 1) / (float)(count - 1);

        float x0 = region_x + region_w * t0;
        float x1 = region_x + region_w * t1;
        float y0 = center_y - samples[i] * amplitude;
        float y1 = center_y - samples[i + 1] * amplitude;

        float dx = x1 - x0;
        float dy = y1 - y0;
        float length = sqrtf(dx * dx + dy * dy);
        if (length < 0.001f)
        {
            continue;
        }
        float nx = -dy / length * thickness * 0.5f;
        float ny = dx / length * thickness * 0.5f;

        float c0[4], c1[4];
        ui_theme_ramp(api, host, t0, 1.0f, c0);
        ui_theme_ramp(api, host, t1, 1.0f, c1);

        api->draw_triangle(host, x0 + nx, y0 + ny, x0 - nx, y0 - ny, x1 + nx, y1 + ny, c0);
        api->draw_triangle(host, x0 - nx, y0 - ny, x1 - nx, y1 - ny, x1 + nx, y1 + ny, c1);
    }
}

static void draw_spectrum_circular(double time_seconds)
{
    float center_x = (float)g_layout.width * 0.5f;
    float center_y = g_layout.ring_center_y;
    float base_radius = g_layout.ring_base_r;
    float max_amplitude = g_layout.ring_max_amp;
    float rotation = (float)(time_seconds * 7.0);

    for (int i = 0; i < SPECTRUM_COUNT; i++)
    {
        float value = SPECTRUM_BARS[i];
        if (value > 1.0f) value = 1.0f;
        value = powf(value, 0.72f);
        float amplitude = 4.0f + value * max_amplitude;
        float t = (float)i / (float)(SPECTRUM_COUNT > 1 ? SPECTRUM_COUNT - 1 : 1);

        float angle0 = rotation + 360.0f * (float)i / (float)SPECTRUM_COUNT;
        float angle1 = rotation + 360.0f * (float)(i + 1) / (float)SPECTRUM_COUNT - 1.5f;

        float color[4];
        ui_theme_ramp(api, host, t, 0.45f + 0.55f * value, color);
        api->draw_ring_arc(host, center_x, center_y, base_radius,
                           base_radius + amplitude, angle0, angle1, color);
    }
}

/* ---------- 播放列表面板 ---------- */

/* ---------- 播放列表面板（行绘制 / 滚动条独立成职责函数） ---------- */

/* 路径取文件名（不含目录） */
static void path_file_name(const char* path, char* out, size_t cap)
{
    ui_path_file_name(path, out, cap);
}

/* 行显示名：取路径 basename 并去扩展名 */
static void row_display_name(int row, char* out, size_t cap)
{
    const char* path = api->get_track_path(host, row);
    path_file_name(path, out, cap);
    char* dot = strrchr(out, '.');
    if (dot != NULL && dot != out)
    {
        *dot = '\0';
    }
}

/* 单行：悬停/当前高亮 + 播放脉冲标记 + 序号 + 名称 */
static void draw_playlist_row(int track, int display_row, int current, float anim,
                              float panel_x, float panel_w, float row_y)
{
    int is_current = track == current;
    int is_hover = display_row == LIST_HOVER;
    int is_sel = display_row == g_list_sel;

    /* 多选：已勾选行底衬（X 切换 / Shift 范围 / Ctrl+A 全选） */
    if (g_multi_active && display_row >= 0 && display_row < LIST_MULTI_MAX &&
        g_multi_sel[display_row] && !is_sel)
    {
        float multi[4];
        ui_theme_copy_alpha(multi, api->get_theme_color(host, YIA_THEME_COLOR_FOCUS),
                            0.16f * anim);
        api->draw_rounded_rect(host, panel_x + 10.0f * UI_SCALE, row_y + 4.0f * UI_SCALE,
                               panel_w - 20.0f * UI_SCALE, UI_ROW_H - 8.0f * UI_SCALE,
                               12.0f * UI_SCALE, multi);
    }

    if (is_current || is_sel || (is_hover && LIST_HOVER_ANIM > 0.01f))
    {
        float highlight[4];
        float alpha = is_current ? 0.70f : (is_sel ? 0.48f : 0.40f * LIST_HOVER_ANIM);
        ui_theme_copy_alpha(highlight, api->get_theme_color(host, YIA_THEME_COLOR_PANEL),
                            alpha * anim);
        api->draw_rounded_rect(host, panel_x + 10.0f * UI_SCALE, row_y + 4.0f * UI_SCALE,
                               panel_w - 20.0f * UI_SCALE, UI_ROW_H - 8.0f * UI_SCALE,
                               12.0f * UI_SCALE, highlight);
    }
    if (is_sel && !is_current)
    {
        float selbar[4];
        ui_theme_color(api, host, YIA_THEME_COLOR_FOCUS, 0.85f * anim, selbar);
        api->draw_rounded_rect(host, panel_x + 16.0f * UI_SCALE, row_y + 16.0f * UI_SCALE,
                               2.0f * UI_SCALE, UI_ROW_H - 32.0f * UI_SCALE,
                               1.0f * UI_SCALE, selbar);
    }
    if (is_current)
    {
        float pulse = 0.6f + 0.4f * sinf((float)NOW * 3.0f);
        float marker[4];
        ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, anim * pulse, marker);
        api->draw_rounded_rect(host, panel_x + 16.0f * UI_SCALE, row_y + 14.0f * UI_SCALE,
                               3.0f * UI_SCALE, UI_ROW_H - 28.0f * UI_SCALE,
                               1.5f * UI_SCALE, marker);
    }

    char index_text[16];
    snprintf(index_text, sizeof(index_text), "%02d", display_row + 1);
    float idx_rgba[4];
    ui_theme_copy_alpha(idx_rgba, api->get_theme_color(host, YIA_THEME_COLOR_DIM), 0.62f * anim);
    api->draw_text(host, panel_x + 26.0f * UI_SCALE,
                   row_y + (UI_ROW_H - 13.0f * UI_SCALE) * 0.5f,
                   index_text, 13.0f * UI_SCALE, idx_rgba);

    char name[256];
    yia_track_info_t info;
    int has_info = api->get_track_info_at(host, track, &info);
    if (has_info && info.title != NULL && info.title[0] != '\0')
    {
        if (info.artist != NULL && info.artist[0] != '\0')
        {
            snprintf(name, sizeof(name), "%s - %s", info.artist, info.title);
        }
        else
        {
            snprintf(name, sizeof(name), "%s", info.title);
        }
    }
    else
    {
        row_display_name(track, name, sizeof(name));
    }

    float name_rgba[4];
    ui_theme_color(api, host,
                   is_current ? YIA_THEME_COLOR_ACCENT :
                   (is_sel ? YIA_THEME_COLOR_FOCUS : YIA_THEME_COLOR_TEXT),
                   anim, name_rgba);

    /* 过滤/搜索命中高亮：在名称里标出第一处匹配（颜色图元先画，文字覆盖其上） */
    if ((g_filter_mode || g_search_open) && g_search_query[0] != '\0')
    {
        int pos = text_find_ci(name, g_search_query);
        if (pos >= 0)
        {
            float name_x = panel_x + 64.0f * UI_SCALE;
            float name_max_w = panel_w - 158.0f * UI_SCALE;
            char prefix[256];
            int prefix_len = pos < (int)sizeof(prefix) - 1 ? pos : (int)sizeof(prefix) - 1;
            memcpy(prefix, name, (size_t)prefix_len);
            prefix[prefix_len] = '\0';
            char matched[128];
            int match_len = (int)strlen(g_search_query);
            if (match_len > (int)sizeof(matched) - 1)
            {
                match_len = (int)sizeof(matched) - 1;
            }
            memcpy(matched, name + pos, (size_t)match_len);
            matched[match_len] = '\0';
            float prefix_w = api->measure_text(host, prefix, 16.0f * UI_SCALE);
            float match_w = api->measure_text(host, matched, 16.0f * UI_SCALE);
            if (prefix_w < name_max_w && match_w > 2.0f)
            {
                if (prefix_w + match_w > name_max_w)
                {
                    match_w = name_max_w - prefix_w;
                }
                float hl[4];
                ui_theme_color(api, host, YIA_THEME_COLOR_FOCUS, 0.20f * anim, hl);
                api->draw_rounded_rect(host, name_x + prefix_w - 2.0f * UI_SCALE,
                                       row_y + (UI_ROW_H - 22.0f * UI_SCALE) * 0.5f,
                                       match_w + 4.0f * UI_SCALE, 22.0f * UI_SCALE,
                                       4.0f * UI_SCALE, hl);
            }
        }
    }

    api->draw_text_ellipsized(host, panel_x + 64.0f * UI_SCALE,
                              row_y + (UI_ROW_H - 16.0f * UI_SCALE) * 0.5f, name,
                              16.0f * UI_SCALE, name_rgba, panel_w - 158.0f * UI_SCALE);

    /* 时长（右对齐，收藏 ♥ 之前） */
    if (has_info && info.duration > 0.0)
    {
        const char* duration_text = api->format_time(host, info.duration);
        float duration_w = api->measure_text(host, duration_text, 11.0f * UI_SCALE);
        float duration_x = panel_x + panel_w - 50.0f * UI_SCALE - duration_w;
        float duration_rgba[4];
        ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.78f * anim, duration_rgba);
        api->draw_text(host, duration_x, row_y + (UI_ROW_H - 11.0f * UI_SCALE) * 0.5f,
                       duration_text, 11.0f * UI_SCALE, duration_rgba);
    }

    /* 收藏 ♥（行尾；滚动条在 panel_w-8，留出右侧安全区） */
    if (api->is_favorite(host, track))
    {
        float heart[4];
        ui_theme_color(api, host, YIA_THEME_COLOR_WARN, 0.90f * anim, heart);
        api->draw_text(host, panel_x + panel_w - 30.0f * UI_SCALE,
                       row_y + (UI_ROW_H - 13.0f * UI_SCALE) * 0.5f,
                       "♥", 13.0f * UI_SCALE, heart);
    }
}

/* 滚动条：几何 + 命中 + 拖拽/翻页交互 + 绘制 */
static void draw_playlist_scrollbar(int count, float anim, float panel_x,
                                    float panel_w, float content_y, float visible_height)
{
    float total_height = (float)count * UI_ROW_H;
    if (total_height <= visible_height)
    {
        return;
    }

    float scroll_ratio = LIST_SCROLL / (total_height - visible_height);
    if (scroll_ratio < 0.0f) scroll_ratio = 0.0f;
    if (scroll_ratio > 1.0f) scroll_ratio = 1.0f;
    float scrollbar_h = 40.0f * UI_SCALE;
    if (visible_height * (visible_height / total_height) > scrollbar_h)
    {
        scrollbar_h = visible_height * (visible_height / total_height);
    }
    float scrollbar_x = panel_x + panel_w - 9.0f * UI_SCALE;
    float scrollbar_y = content_y + scroll_ratio * (visible_height - scrollbar_h);

    int track_hover = point_in(scrollbar_x - 10.0f * UI_SCALE, content_y, 28.0f * UI_SCALE, visible_height);
    int thumb_hover = point_in(scrollbar_x - 10.0f * UI_SCALE, scrollbar_y, 28.0f * UI_SCALE, scrollbar_h);
    if (track_hover || thumb_hover)
    {
        api->mark_plugin_ui_hover(host);
    }

    /* 标准滚动条交互：按住拇指拖动（保持按下点相对位置）；点轨道空白跳页 */
    if (MOUSE_PRESSED && track_hover)
    {
        LIST_SCROLLBAR_DRAG = 1;
        LIST_SCROLLBAR_GRAB = thumb_hover
                             ? (scrollbar_h > 1.0f ? (MOUSE_Y - scrollbar_y) / scrollbar_h : 0.0f)
                             : 0.5f;
        if (LIST_SCROLLBAR_GRAB < 0.0f) LIST_SCROLLBAR_GRAB = 0.0f;
        if (LIST_SCROLLBAR_GRAB > 1.0f) LIST_SCROLLBAR_GRAB = 1.0f;

        if (!thumb_hover)
        {
            float denom = visible_height - scrollbar_h;
            float new_scroll = denom > 1.0f
                                   ? (MOUSE_Y - content_y - LIST_SCROLLBAR_GRAB * scrollbar_h) / denom *
                                         (total_height - visible_height)
                                   : 0.0f;
            float max_scroll = total_height - visible_height;
            if (new_scroll < 0.0f) new_scroll = 0.0f;
            if (new_scroll > max_scroll) new_scroll = max_scroll;
            LIST_SCROLL = new_scroll;
        }
    }
    if (LIST_SCROLLBAR_DRAG && MOUSE_LEFT)
    {
        float denom = visible_height - scrollbar_h;
        float target_scroll = denom > 1.0f
                                  ? (MOUSE_Y - content_y - LIST_SCROLLBAR_GRAB * scrollbar_h) / denom *
                                        (total_height - visible_height)
                                  : 0.0f;
        float max_scroll = total_height - visible_height;
        if (target_scroll < 0.0f) target_scroll = 0.0f;
        if (target_scroll > max_scroll) target_scroll = max_scroll;
        LIST_SCROLL = target_scroll;
    }
    if (LIST_SCROLLBAR_DRAG && MOUSE_RELEASED)
    {
        LIST_SCROLLBAR_DRAG = 0;
    }

    float thumb[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT,
                   (LIST_SCROLLBAR_DRAG || thumb_hover ? 0.45f : 0.18f) * anim, thumb);
    api->draw_rounded_rect(host, scrollbar_x, scrollbar_y, 4.0f * UI_SCALE, scrollbar_h,
                           2.0f * UI_SCALE, thumb);
}

/* 列表行右键菜单：收藏/上移/下移/移除（全部走现有 SDK 能力） */
static void draw_context_menu(void)
{
    if (!g_ctx_open)
    {
        return;
    }
    if (g_ctx_row < 0 || g_ctx_row >= LIST_TRACK_COUNT)
    {
        g_ctx_open = 0;
        return;
    }

    int favorite = api->is_favorite(host, g_ctx_row);
    const char* items[4];
    items[0] = api->get_ui_text(host, favorite ? "unfavorite" : "favorite");
    items[1] = api->get_ui_text(host, "move_up");
    items[2] = api->get_ui_text(host, "move_down");
    items[3] = api->get_ui_text(host, "remove");

    int pick = api->ui_menu(host, 0x5949414DULL, g_ctx_x, g_ctx_y, items, 4);
    if (pick >= 0)
    {
        switch (pick)
        {
        case 0:
            api->toggle_favorite(host, g_ctx_row);
            break;
        case 1:
            if (g_ctx_row > 0)
            {
                api->queue_move(host, g_ctx_row, g_ctx_row - 1);
            }
            break;
        case 2:
            if (g_ctx_row + 1 < LIST_TRACK_COUNT)
            {
                api->queue_move(host, g_ctx_row, g_ctx_row + 1);
            }
            break;
        case 3:
            api->queue_remove(host, g_ctx_row);
            break;
        default:
            break;
        }
        g_ctx_open = 0;
    }
}

static void draw_playlist(void)
{
    if (LIST_ANIM <= 0.01f)
    {
        return;
    }

    int count = list_row_count();
    int current = api->get_current_index(host);
    float anim = LIST_ANIM * LIST_ANIM * (3.0f - 2.0f * LIST_ANIM);
    float panel_x = LIST_PANEL_X;
    float panel_y = LIST_PANEL_Y;
    float panel_w = LIST_PANEL_W;
    float panel_h = LIST_PANEL_H;
    float content_y = LIST_CONTENT_Y;

    /* 面板 = 主题背景色 + 一层极淡的白色抬升，保证面板在星空上可分辨 */
    float panel[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_BG, 0.96f * anim, panel);
    api->draw_rounded_rect(host, panel_x, panel_y, panel_w, panel_h, 18.0f, panel);
    float panel_lift[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_PANEL, 0.06f * anim, panel_lift);
    api->draw_rounded_rect(host, panel_x, panel_y, panel_w, panel_h, 18.0f, panel_lift);
    ui_debug_rect(api, host, panel_x, panel_y, panel_w, panel_h, "list");

    int visible_rows = LIST_VISIBLE_ROWS;
    int first_row = (int)(LIST_SCROLL / UI_ROW_H);
    for (int row = first_row; row < first_row + visible_rows && row < count; row++)
    {
        float row_y = content_y + UI_ROW_H * (float)row - LIST_SCROLL;
        /* 只绘制完整落在内容区内的行：部分溢出的行跳过（表头区绝无行侵入） */
        if (row_y < content_y - 0.5f || row_y + UI_ROW_H > panel_y + panel_h + 0.5f)
        {
            continue;
        }
        int track = list_row_track(row);
        if (track < 0)
        {
            continue;
        }
        draw_playlist_row(track, row, current, anim, panel_x, panel_w, row_y);
    }

    /* 过滤无结果：内容区居中提示，避免只剩空面板 */
    if (count == 0 && g_filter_mode && g_search_query[0] != '\0')
    {
        const char* empty_text = api->get_ui_text(host, "filter_empty");
        float empty_size = 13.0f * UI_SCALE;
        float empty_w = api->measure_text(host, empty_text, empty_size);
        float empty_rgba[4];
        ui_theme_copy_alpha(empty_rgba, api->get_theme_color(host, YIA_THEME_COLOR_DIM), 0.85f * anim);
        api->draw_text(host, panel_x + (panel_w - empty_w) * 0.5f,
                       content_y + 42.0f * UI_SCALE, empty_text, empty_size, empty_rgba);
    }

    /* 拖拽排序：目标插入位置指示线 + 源行压暗 */
    if (g_drag_active && g_drag_target >= 0 && count > 0 && g_press_row >= 0)
    {
        float line_y = content_y + UI_ROW_H * (float)g_drag_target - LIST_SCROLL;
        if (line_y < content_y)
        {
            line_y = content_y;
        }
        float limit = panel_y + panel_h - 6.0f;
        if (line_y > limit)
        {
            line_y = limit;
        }
        float line[4];
        ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.9f * anim, line);
        api->draw_rounded_rect(host, panel_x + 10.0f, line_y - 1.0f,
                               panel_w - 20.0f, 2.0f, 1.0f, line);

        float src_y = content_y + UI_ROW_H * (float)g_press_row - LIST_SCROLL;
        if (src_y >= content_y && src_y + UI_ROW_H <= panel_y + panel_h)
        {
            float dim[4];
            ui_theme_copy_alpha(dim, api->get_theme_color(host, YIA_THEME_COLOR_SCRIM), 0.45f * anim);
            api->draw_rounded_rect(host, panel_x + 10.0f, src_y + 4.0f,
                                   panel_w - 20.0f, UI_ROW_H - 8.0f, 12.0f, dim);
        }
    }

    draw_playlist_scrollbar(count, anim, panel_x, panel_w, content_y, panel_h - g_layout.list_header_h);

    /* 表头最上层：底衬压住滚动溢出的行，再画标题与分隔线。
       底衬用圆角上沿 + 方角下沿，避免方角盖掉面板顶部圆角 */
    float header_cover_h = content_y - 10.0f - panel_y;
    float header_r = 18.0f;
    float header_bg[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_BG, 0.99f * anim, header_bg);
    api->draw_rounded_rect(host, panel_x, panel_y, panel_w, header_cover_h, header_r, header_bg);
    api->draw_quad(host, panel_x, panel_y + header_r, panel_w, header_cover_h - header_r, header_bg);
    float header_lift[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_PANEL, 0.06f * anim, header_lift);
    api->draw_rounded_rect(host, panel_x, panel_y, panel_w, header_cover_h, header_r, header_lift);
    api->draw_quad(host, panel_x, panel_y + header_r, panel_w, header_cover_h - header_r, header_lift);

    char header[160];
    if (g_filter_mode)
    {
        if (g_search_query[0] != '\0')
        {
            snprintf(header, sizeof(header), api->get_ui_text(host, "filter_header"),
                     g_search_query, count, LIST_TRACK_COUNT);
        }
        else
        {
            snprintf(header, sizeof(header), api->get_ui_text(host, "filter_prompt"),
                     LIST_TRACK_COUNT);
        }
    }
    else
    {
        snprintf(header, sizeof(header), api->get_ui_text(host, "playlist_header"), count);
    }
    float header_rgba[4];
    ui_theme_copy_alpha(header_rgba, api->get_theme_color(host, YIA_THEME_COLOR_TEXT), anim);
    api->draw_text(host, panel_x + 22.0f * UI_SCALE,
                   panel_y + (g_layout.list_header_h - 17.0f * UI_SCALE) * 0.5f,
                   header, 17.0f * UI_SCALE, header_rgba);

    /* 右侧总时长（仅普通列表态；筛选态标题已带 M/N） */
    if (!g_filter_mode && g_list.total_duration > 0.0f)
    {
        char meta[64];
        snprintf(meta, sizeof(meta), api->get_ui_text(host, "playlist_total"),
                 api->format_time(host, (double)g_list.total_duration));
        float meta_size = 10.5f * UI_SCALE;
        float meta_w = api->measure_text(host, meta, meta_size);
        float meta_rgba[4];
        ui_theme_copy_alpha(meta_rgba, api->get_theme_color(host, YIA_THEME_COLOR_DIM), 0.80f * anim);
        api->draw_text(host, panel_x + panel_w - 22.0f * UI_SCALE - meta_w,
                       panel_y + (g_layout.list_header_h - 12.0f * UI_SCALE) * 0.5f,
                       meta, meta_size, meta_rgba);
    }

    float divider[4];
    ui_theme_copy_alpha(divider, api->get_theme_color(host, YIA_THEME_COLOR_DIVIDER), 0.08f * anim);
    api->draw_quad(host, panel_x + 16.0f, content_y - 10.0f, panel_w - 32.0f, 1.0f, divider);

    draw_context_menu();
}

/* ---------- 歌词 ---------- */

/* 歌词衬底：中间实、上下渐隐的暗色带，压住星空避免"字里透星" */
static void draw_lyrics_scrim(void)
{
    float c[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_SCRIM, 0.34f, c);
    float zero[4] = { c[0], c[1], c[2], 0.0f };
    float line_h = g_layout.lyric_line_h;
    float center = g_layout.lyric_center_y;
    float top = center - 2.6f * line_h;
    float bottom = center + 2.6f * line_h;
    float width = (float)g_layout.width;

    api->draw_gradient_quad(host, 0.0f, top, width, line_h, zero, c);
    api->draw_quad(host, 0.0f, top + line_h, width,
                   (bottom - top) - 2.0f * line_h, c);
    api->draw_gradient_quad(host, 0.0f, bottom - line_h, width, line_h, c, zero);
}

/* 增强 LRC：普通模式，按词时间逐个点亮 */
static int utf8_char_bytes(const char* text)
{
    unsigned char c = (unsigned char)text[0];
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

static unsigned int lyric_hash(unsigned int line, unsigned int word,
                               unsigned int ch)
{
    unsigned int h = line * 73856093u ^ word * 19349663u ^ ch * 83492791u;
    h ^= h >> 13;
    h *= 0x85ebca6bu;
    h ^= h >> 16;
    return h;
}

/* 增强 LRC：plain=逐词点亮；scatter=逐字随机位置弹出 */
/* 增强 LRC：0 plain / 1 scatter / 2 glitch / 3 typewriter / 4 wave / 5 ink */
static void draw_karaoke_words(int line_index, float draw_x, float y,
                               float size, float alpha)
{
    if (api->get_lyrics_word_count == NULL)
    {
        return;
    }
    int word_count = api->get_lyrics_word_count(host, line_index);
    if (word_count <= 0)
    {
        return;
    }

    double position = api->get_position(host) + api->get_lyrics_offset(host);
    float cursor_x = draw_x;
    float accent[4];
    float upcoming[4];
    float shadow[4];
    float split[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, alpha * 0.95f, accent);
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, alpha * 0.38f, upcoming);
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, alpha * 0.18f, shadow);
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT_2, alpha * 0.55f, split);

    for (int w = 0; w < word_count; w++)
    {
        const char* word = api->get_lyrics_word_text(host, line_index, w);
        if (word == NULL || word[0] == '\0')
        {
            continue;
        }
        float word_w = api->measure_text(host, word, size);
        double word_time = api->get_lyrics_word_time(host, line_index, w);
        double next_time = (w + 1 < word_count)
                               ? api->get_lyrics_word_time(host, line_index, w + 1)
                               : word_time + 0.45;
        if (next_time <= word_time)
        {
            next_time = word_time + 0.45;
        }
        int played_word = position + 0.01 >= word_time;

        int char_count = 0;
        for (const char* p = word; *p != '\0'; p += utf8_char_bytes(p))
        {
            char_count++;
        }
        if (char_count <= 0)
        {
            cursor_x += word_w;
            continue;
        }

        const char* p = word;
        float char_x = cursor_x;
        for (int c = 0; c < char_count && *p != '\0'; c++)
        {
            int bytes = utf8_char_bytes(p);
            char glyph[8];
            if (bytes > 7) bytes = 7;
            memcpy(glyph, p, (size_t)bytes);
            glyph[bytes] = '\0';
            float glyph_w = api->measure_text(host, glyph, size);

            double char_time = word_time +
                               (next_time - word_time) * (double)c / (double)char_count;
            double age = position - char_time;
            int played = age >= -0.01;
            float t = (float)(age > 0.0 ? age : 0.0);

            if (g_lyrics_fx == 3)
            {
                /* 打字机：未到时间完全不画，到点直接出现 */
                if (!played)
                {
                    char_x += glyph_w;
                    p += bytes;
                    continue;
                }
                float ca[4] = { accent[0], accent[1], accent[2], alpha };
                api->draw_text(host, char_x, y, glyph, size, ca);
                if (t < 0.10f)
                {
                    float block[4] = { accent[0], accent[1], accent[2], alpha * 0.8f };
                    api->draw_quad(host, char_x + glyph_w, y + 2.0f,
                                   2.0f, size - 4.0f, block);
                }
            }
            else if (g_lyrics_fx == 4)
            {
                /* 波浪：整行字按播放时间做正弦上下位移 */
                float phase = (float)(position * 2.8) + (float)c * 0.55f +
                              (float)w * 0.42f;
                float oy = sinf(phase) * 4.5f;
                float ca[4] = { upcoming[0], upcoming[1], upcoming[2],
                                played ? alpha * 0.95f : alpha * 0.38f };
                api->draw_text(host, char_x, y + oy, glyph, size, ca);
            }
            else if (g_lyrics_fx == 1 && played)
            {
                /* 随机逐字弹出 */
                float p01 = t < 0.40f ? t / 0.40f : 1.0f;
                float ease = 1.0f - powf(1.0f - p01, 3.0f);
                unsigned int h = lyric_hash((unsigned)line_index, (unsigned)w, (unsigned)c);
                float dx0 = (float)(h & 0xFF) / 255.0f * 2.0f - 1.0f;
                float dy0 = (float)((h >> 8) & 0xFF) / 255.0f * 2.0f - 1.0f;
                float scale = 0.28f + 0.72f * ease;
                float gx = char_x + dx0 * 22.0f * (1.0f - ease);
                float gy = y + dy0 * 16.0f * (1.0f - ease) +
                           (size - size * scale) * 0.5f;
                float ca[4] = { accent[0], accent[1], accent[2], alpha * ease };
                float cs[4] = { shadow[0], shadow[1], shadow[2], alpha * 0.20f * ease };
                api->draw_text(host, gx + 1.0f, gy + 1.0f, glyph, size * scale, cs);
                api->draw_text(host, gx, gy, glyph, size * scale, ca);
            }
            else if (g_lyrics_fx == 2 && played)
            {
                /* 故障：横向抖动 + 红蓝分离 */
                unsigned int h = lyric_hash((unsigned)line_index, (unsigned)w, (unsigned)c) ^
                                 (unsigned int)(g_ui_frame_time * 18.0);
                float jitter = ((float)(h & 0xFF) / 255.0f - 0.5f) * 5.0f;
                float ca[4] = { accent[0], accent[1], accent[2], alpha * 0.95f };
                api->draw_text(host, char_x + jitter - 2.0f, y, glyph, size, split);
                api->draw_text(host, char_x + jitter + 2.0f, y, glyph, size, split);
                api->draw_text(host, char_x + jitter, y, glyph, size, ca);
            }
            else if (g_lyrics_fx == 5 && played)
            {
                /* 墨滴：先扩散淡墨圆，再让字淡入落定 */
                float p01 = t < 0.55f ? t / 0.55f : 1.0f;
                float ease = 1.0f - powf(1.0f - p01, 3.0f);
                float halo[4] = { accent[0], accent[1], accent[2], alpha * 0.14f * ease };
                api->draw_circle(host, char_x + glyph_w * 0.5f, y + size * 0.50f,
                                 (4.0f + 12.0f * ease) * (size / 32.0f), halo);
                float ca[4] = { accent[0], accent[1], accent[2], alpha * ease };
                api->draw_text(host, char_x, y + (1.0f - ease) * 3.0f,
                               glyph, size, ca);
            }
            else
            {
                float ca_alpha = (g_lyrics_fx == 0)
                                     ? (played_word ? alpha * 0.95f : alpha * 0.38f)
                                     : alpha * 0.38f;
                float ca[4] = { upcoming[0], upcoming[1], upcoming[2], ca_alpha };
                api->draw_text(host, char_x, y, glyph, size, ca);
            }
            char_x += glyph_w;
            p += bytes;
        }
        cursor_x += word_w;
    }
}

static void draw_lyrics(const yia_track_info_t* track)
{
    (void)track;
    int count = api->get_lyrics_line_count(host);
    if (count <= 0 || LYRICS_FADE <= 0.01f)
    {
        return;
    }

    draw_lyrics_scrim();

    /* 几何与字号全部来自布局令牌：行距与字号都只乘一次 UI_SCALE（修正此前的 s² 二次放大） */
    float center_x = g_layout.lyric_center_x;
    float center_y = g_layout.lyric_center_y;
    float max_width = g_layout.lyric_max_w;
    float line_height = g_layout.lyric_line_h;
    float base_size = g_layout.lyric_base_size;
    float side_size = g_layout.lyric_side_size;
    float fade = LYRICS_FADE;

    /* 连续行索引以基准行高为单位（scroll 按基准累加，不受 UI_SCALE 影响）；
       绘制布局再乘放大后行高，放大后行距拉开且居中/滚动不偏移 */
    float line_pos = LYRICS_SCROLL / LYRICS_LINE_HEIGHT;
    int center_line = (int)(line_pos + 0.5f);
    int first = center_line - 3;
    int last = center_line + 3;
    if (first < 0) first = 0;
    if (last > count - 1) last = count - 1;

    for (int i = first; i <= last; i++)
    {
        float offset = ((float)i - line_pos) * line_height;
        float distance = fabsf(offset) / line_height;
        if (distance > 1.0f) distance = 1.0f;

        /* 连续字号（不再 2px 量化）：布局按 base_size 建一次，动画仅 scale 变换 */
        float eased = distance * distance * (3.0f - 2.0f * distance);
        float size = base_size + (side_size - base_size) * eased;
        float scale = size / base_size;
        float alpha = (1.0f - 0.62f * eased) * fade;
        float color[4];
        ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, alpha, color);

        const char* text = api->get_lyrics_line_text(host, i);
        struct lyrics_slot_s* slot = &LYRICS_SLOTS[i - first];
        if (text == NULL)
        {
            continue;
        }
        /* 行文本 / 窗口宽度变化才重建布局（平时每帧零重排） */
        if (slot->layout == NULL || slot->max_width != max_width ||
            strcmp(slot->text, text) != 0)
        {
            if (slot->layout != NULL)
            {
                api->line_layout_destroy(host, slot->layout);
                slot->layout = NULL;
            }
            slot->layout = api->line_layout_create(host, text, base_size, 1, max_width);
            if (slot->layout == NULL)
            {
                api->log(host, "builtin_ui: 歌词行布局创建失败");
                continue;
            }
            size_t copy_len = strlen(text);
            if (copy_len >= sizeof(slot->text))
            {
                copy_len = sizeof(slot->text) - 1;
            }
            memcpy(slot->text, text, copy_len);
            slot->text[copy_len] = '\0';
            slot->max_width = max_width;
        }

        float y = center_y + offset - size * 0.5f;
        float text_w = api->line_layout_width(host, slot->layout);
        float draw_x = center_x - text_w * scale * 0.5f;
        if (i == center_line)
        {
            /* 当前行加一层暖色微光（同布局放大 1.06 倍、低透明度），提升聚焦感 */
            float glow[4];
            ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, alpha * 0.10f, glow);
            api->line_layout_draw(host, slot->layout,
                                  center_x - text_w * scale * 1.06f * 0.5f,
                                  y - size * 0.03f, scale * 1.06f, glow);
        }
        if (i == center_line && api->get_lyrics_word_count != NULL &&
            api->get_lyrics_word_count(host, i) > 0)
        {
            if (g_lyrics_fx != 3 && g_lyrics_fx != 4)
            {
                float dim[4];
                ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, alpha * 0.42f, dim);
                api->line_layout_draw(host, slot->layout, draw_x, y, scale, dim);
            }
            draw_karaoke_words(i, draw_x, y, size, alpha);
        }
        else
        {
            api->line_layout_draw(host, slot->layout, draw_x, y, scale, color);
        }
    }
}

/* ---------- 临时提示（toast）渲染 ---------- */

static void draw_toast(void)
{
    char text[256];
    float age_ratio = 0.0f;
    if (!api->get_toast(host, text, (int)sizeof(text), &age_ratio))
    {
        return;
    }

    int window_w = WIN_W;
    (void)WIN_H;
    float s = UI_SCALE;
    float center_x = (float)window_w * 0.5f;

    float fade_in = age_ratio > 0.85f ? (1.0f - age_ratio) / 0.15f : 1.0f;
    float fade_out = age_ratio < 0.30f ? age_ratio / 0.30f : 1.0f;
    float alpha = fade_in * fade_out;
    if (alpha > 1.0f) alpha = 1.0f;

    float text_size = g_layout.toast_size;
    float text_width = api->measure_text(host, text, text_size);

    /* 顶部安全槽：右侧被信息卡/封面占用时收窄 Toast，长文案省略号截断；
       搜索条打开时下移，避免与搜索条及提示文字重叠。 */
    float right_limit = (float)window_w - 24.0f * s;
    if (g_info_open && !LIST_OPEN)
    {
        float info_x = (float)window_w - 330.0f * s - 24.0f * s;
        if (info_x < right_limit)
        {
            right_limit = info_x - 8.0f * s;
        }
    }
    if (!LIST_OPEN && api->has_album_art(host))
    {
        float art_x = g_layout.art_x;
        if (art_x < right_limit)
        {
            right_limit = art_x - 8.0f * s;
        }
    }
    float max_pill = 2.0f * (right_limit - center_x);
    if (max_pill < 200.0f * s)
    {
        max_pill = 200.0f * s;
    }
    if (max_pill > (float)window_w - 48.0f * s)
    {
        max_pill = (float)window_w - 48.0f * s;
    }

    float pill_w = text_width + g_layout.toast_pad_x;
    if (pill_w > max_pill)
    {
        pill_w = max_pill;
    }
    float pill_h = text_size + g_layout.toast_pad_y;
    float pill_x = center_x - pill_w * 0.5f;
    float pill_y = g_layout.toast_y;
    if (g_search_open)
    {
        pill_y = 80.0f * s;
    }

    /* 胶囊：底色 + 主题强调色圆角描边（圆角描边 API，避免方角/错位） */
    float bg[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_SCRIM, 0.92f * alpha, bg);
    api->draw_rounded_rect(host, pill_x, pill_y, pill_w, pill_h, pill_h * 0.5f, bg);
    ui_debug_rect(api, host, pill_x, pill_y, pill_w, pill_h, "toast");

    float ring[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.45f * alpha, ring);
    api->draw_rounded_rect_outline(host, pill_x, pill_y, pill_w, pill_h,
                                   pill_h * 0.5f, 1.5f * UI_SCALE, ring);

    float text_rgba[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, alpha, text_rgba);
    api->draw_text_ellipsized(host, pill_x + 28.0f * UI_SCALE,
                              pill_y + 12.0f * UI_SCALE, text, text_size,
                              text_rgba, pill_w - 56.0f * UI_SCALE);
}

/* 通用卡片底（实现在 ui_draw；这里补调试矩形与拖拽热区） */
static void draw_card(float x, float y, float w, float h, float radius)
{
    ui_draw_card(api, host, x, y, w, h, radius);
    ui_debug_rect(api, host, x, y, w, h, NULL);

    /* 卡片区域视作插件 UI：避免在面板上拖动时把整个窗口拖走 */
    if (MOUSE_X >= x && MOUSE_X <= x + w && MOUSE_Y >= y && MOUSE_Y <= y + h)
    {
        api->mark_plugin_ui_hover(host);
    }
}

/* 浮层面板垂直居中（实现在 ui_draw） */
/* 空库引导卡片：无曲目时居中显示（纯键盘可达，不依赖鼠标） */
static void draw_empty_state(void)
{
    float s = UI_SCALE;
    float w = 520.0f * s;
    float h = 236.0f * s;
    float x = ((float)g_layout.width - w) * 0.5f;
    float y = ((float)g_layout.height - h) * 0.5f - 36.0f * s;

    draw_card(x, y, w, h, g_layout.panel_radius);

    /* 唱片图标 */
    float cx = x + w * 0.5f;
    float cy = y + 62.0f * s;
    float disc_r = 32.0f * s;
    float disc[4];
    float groove[4];
    float rim[4];
    float label[4];
    float hole[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_SCRIM, 0.95f, disc);
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.12f, groove);
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.45f, rim);
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT_SOFT, 0.60f, label);
    ui_theme_color(api, host, YIA_THEME_COLOR_SCRIM, 0.98f, hole);
    api->draw_circle(host, cx, cy, disc_r, disc);
    api->draw_ring_arc(host, cx, cy, disc_r * 0.58f, disc_r * 0.60f, 0.0f, 360.0f, groove);
    api->draw_ring_arc(host, cx, cy, disc_r * 0.80f, disc_r * 0.82f, 0.0f, 360.0f, groove);
    api->draw_ring_arc(host, cx, cy, disc_r - 1.5f * s, disc_r, 0.0f, 360.0f, rim);
    api->draw_circle(host, cx, cy, disc_r * 0.30f, label);
    api->draw_circle(host, cx, cy, disc_r * 0.08f, hole);

    float title[4];
    float hint[4];
    float formats[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 1.0f, title);
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.62f, hint);
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.55f, formats);

    float title_size = 22.0f * s;
    const char* title_text = api->get_ui_text(host, "empty_title");
    float title_w = api->measure_text(host, title_text, title_size);
    api->draw_text_shadow(host, x + (w - title_w) * 0.5f, y + 112.0f * s,
                          title_text, title_size, title, 1.5f * s);

    float hint_size = 14.0f * s;
    const char* hint1 = api->get_ui_text(host, "empty_hint1");
    float hint1_w = api->measure_text(host, hint1, hint_size);
    api->draw_text(host, x + (w - hint1_w) * 0.5f, y + 152.0f * s,
                   hint1, hint_size, hint);

    const char* hint2 = api->get_ui_text(host, "empty_hint2");
    float hint2_w = api->measure_text(host, hint2, hint_size);
    api->draw_text(host, x + (w - hint2_w) * 0.5f, y + 178.0f * s,
                   hint2, hint_size, hint);

    float format_size = 11.5f * s;
    const char* format = api->get_ui_text(host, "empty_formats");
    float format_w = api->measure_text(host, format, format_size);
    api->draw_text(host, x + (w - format_w) * 0.5f, y + 208.0f * s,
                   format, format_size, formats);
}

/* 视觉风格名：内置 0..3 用文案表，插件风格用 SDK 名称 */
/* F4：收藏面板（get_favorite_count/get_favorite_path；Enter 按路径反查列表索引播放） */
/* / 搜索条：屏幕上方浮层（列表保持原样，仅高亮匹配行） */
static void draw_search_bar(void)
{
    if (!g_search_open)
    {
        return;
    }

    float s = UI_SCALE;
    float w = 520.0f * s;
    float h = 36.0f * s;
    float x = ((float)g_layout.width - w) * 0.5f;
    float y = 24.0f * s;

    draw_card(x, y, w, h, g_layout.panel_radius);

    float label[4];
    float query[4];
    float count[4];
    float hint[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.85f, label);
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.95f, query);
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.95f, count);
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.60f, hint);

    api->draw_text(host, x + 16.0f * s, y + (h - 12.0f * s) * 0.5f,
                   api->get_ui_text(host, "search_label"), 12.0f * s, label);

    int empty = g_search_query[0] == '\0';
    const char* query_text = empty ? api->get_ui_text(host, "search_placeholder")
                                   : g_search_query;
    float query_rgba[4];
    if (empty)
    {
        ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.55f, query_rgba);
    }
    else
    {
        ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.95f, query_rgba);
    }
    float query_size = 13.0f * s;
    api->draw_text(host, x + 64.0f * s, y + (h - query_size) * 0.5f,
                   query_text, query_size, query_rgba);
    if (!empty && api->is_text_input_active(host) && fmodf((float)NOW, 1.0f) < 0.5f)
    {
        float query_w = api->measure_text(host, query_text, query_size);
        float caret[4];
        ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.70f, caret);
        api->draw_quad(host, x + 64.0f * s + query_w + 2.0f * s,
                       y + 9.0f * s, 1.5f * s, h - 18.0f * s, caret);
    }

    char count_text[64];
    snprintf(count_text, sizeof(count_text),
             api->get_ui_text(host, "search_count"), g_search_match_count);
    float count_size = 11.5f * s;
    float count_w = api->measure_text(host, count_text, count_size);
    api->draw_text(host, x + w - 16.0f * s - count_w,
                   y + (h - count_size) * 0.5f, count_text, count_size, count);

    const char* hint_text = api->get_ui_text(host, "search_hint");
    float hint_size = 10.0f * s;
    float hint_w = api->measure_text(host, hint_text, hint_size);
    api->draw_text(host, x + (w - hint_w) * 0.5f, y + h + 4.0f * s,
                   hint_text, hint_size, hint);
}

/* 设置行：左标签 / 右值 / 细分割线（只读展示） */
/* I：音频信息卡（get_track_info + get_audio_format） */
/* F2：最近播放（get_play_history） */

static void draw_window_buttons(void)
{
    if (LIST_OPEN || any_overlay_open())
    {
        return;
    }

    float s = UI_SCALE;
    float size = 26.0f * s;
    float gap = 6.0f * s;
    float close_x = (float)g_layout.width - 16.0f * s - size;
    float min_x = close_x - size - gap;
    float y = 18.0f * s;
    ui_debug_rect(api, host, min_x, y, size * 2.0f + gap, size, "win");

    /* 浅色主题：按钮底用浅色衬底 + 深色图标，避免黑色叠层压暗图标 */
    const float* bg_slot = api->get_theme_color(host, YIA_THEME_COLOR_BG);
    int light = bg_slot != NULL &&
                (0.2126f * bg_slot[0] + 0.7152f * bg_slot[1] + 0.0722f * bg_slot[2]) > 0.45f;

    float min_bg[4];
    float hover_min = point_in(min_x, y, size, size) ? 1.0f : 0.0f;
    if (light)
    {
        ui_theme_color(api, host, YIA_THEME_COLOR_SCRIM, hover_min ? 0.98f : 0.72f, min_bg);
    }
    else
    {
        ui_theme_color(api, host, YIA_THEME_COLOR_PANEL, hover_min ? 0.40f : 0.18f, min_bg);
    }
    api->draw_rounded_rect(host, min_x, y, size, size, 8.0f * s, min_bg);
    float icon[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT,
                   light ? (hover_min ? 1.0f : 0.80f) : (hover_min ? 0.95f : 0.70f), icon);
    api->draw_line(host, min_x + 8.0f * s, y + size * 0.5f,
                   min_x + size - 8.0f * s, y + size * 0.5f, 1.6f * s, icon);
    if (hover_min)
    {
        api->mark_plugin_ui_hover(host);
    }
    if (MOUSE_PRESSED && hover_min)
    {
        api->minimize_window(host);
    }

    float close_bg[4];
    float hover_close = point_in(close_x, y, size, size) ? 1.0f : 0.0f;
    if (light)
    {
        ui_theme_color(api, host, hover_close ? YIA_THEME_COLOR_WARN : YIA_THEME_COLOR_SCRIM,
                       hover_close ? 0.35f : 0.72f, close_bg);
    }
    else
    {
        ui_theme_color(api, host, hover_close ? YIA_THEME_COLOR_WARN : YIA_THEME_COLOR_PANEL,
                       hover_close ? 0.55f : 0.18f, close_bg);
    }
    api->draw_rounded_rect(host, close_x, y, size, size, 8.0f * s, close_bg);
    if (light)
    {
        ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, hover_close ? 1.0f : 0.78f, icon);
    }
    else
    {
        ui_theme_color(api, host, hover_close ? YIA_THEME_COLOR_TEXT : YIA_THEME_COLOR_DIM,
                       hover_close ? 0.95f : 0.75f, icon);
    }
    api->draw_line(host, close_x + 8.0f * s, y + 8.0f * s,
                   close_x + size - 8.0f * s, y + size - 8.0f * s, 1.6f * s, icon);
    api->draw_line(host, close_x + size - 8.0f * s, y + 8.0f * s,
                   close_x + 8.0f * s, y + size - 8.0f * s, 1.6f * s, icon);
    if (hover_close)
    {
        api->mark_plugin_ui_hover(host);
    }
    if (MOUSE_PRESSED && hover_close)
    {
        api->request_quit(host);
    }
}

/* ---------- 迷你模式 ---------- */

/* ---------- 浮层包装（绘制在 ui_panels；这里只做互斥判断） ---------- */
static void draw_favorites_panel(void)
{
    if (!g_fav_open || LIST_OPEN || g_help_open || g_eq_open || g_settings_open)
    {
        return;
    }
    ui_panels_draw_favorites(host, api, &g_layout, &g_fav_sel);
}

static void draw_eq_panel(void)
{
    if (!g_eq_open || LIST_OPEN || g_help_open)
    {
        return;
    }
    ui_panels_draw_eq(host, api, &g_layout, &g_eq_sel, g_eq_preset_label);
}

static void draw_info_panel(void)
{
    if (!g_info_open || LIST_OPEN || g_help_open)
    {
        return;
    }
    ui_panels_draw_info(host, api, &g_layout);
}

static void draw_history_panel(void)
{
    if (!g_history_open || LIST_OPEN || g_help_open)
    {
        return;
    }
    ui_panels_draw_history(host, api, &g_layout, &g_history_sel);
}

/* F3：设置面板（绘制实现在 ui_settings；这里只做互斥判断与状态转发） */
static void draw_settings_panel(void)
{
    if (!g_settings_open || LIST_OPEN || g_help_open || g_eq_open)
    {
        return;
    }
    ui_settings_draw(host, api, &g_layout, &g_settings_tab,
                     loop_mode_label(api->get_loop_mode(host)), NOW);
}

/* ---------- 主绘制 ---------- */

/* ---------- 帧更新（高内聚：每阶段一个职责；经组件宏交互，低耦合） ---------- */

/* 帧通用：快照单刷新 + 帧间隔 + 布局令牌（ui_layout_t 每帧按窗口尺寸重算） */
static float update_frame_common(double time, float window_w, float window_h)
{
    g_frame_seq++;      /* 本帧快照标识：帧首递增，帧内后续访问复用 */
    (void)ui_frame();   /* 输入快照：每帧一次刷新点，全帧一致 */

    double frame_delta = LAST_FRAME_TIME > 0.0 ? time - LAST_FRAME_TIME : 0.016;
    if (frame_delta > 0.05) frame_delta = 0.05;   /* 上限：最小化/卡顿后不跳变 */
    LAST_FRAME_TIME = time;

    LIST_TRACK_COUNT = api->get_track_count(host);   /* 帧级快照 */
    ui_layout_update(&g_layout, window_w, window_h);
    LYRICS_LINE_HEIGHT = g_layout.lyric_line_h;      /* 歌词滚动/字号共用同一行高 */

    /* 列表悬停高亮淡入淡出（沿用上一帧的 hover 行，允许 1 帧延迟） */
    {
        float hover_target = (LIST_HOVER >= 0) ? 1.0f : 0.0f;
        float hover_speed = 14.0f * (float)frame_delta;
        if (hover_speed > 1.0f)
        {
            hover_speed = 1.0f;
        }
        LIST_HOVER_ANIM += (hover_target - LIST_HOVER_ANIM) * hover_speed;
    }
    return (float)frame_delta;
}

/* 底部栏：淡入目标 + 拾取标记（屏蔽窗口拖拽） */
static void update_bottom_bar_hover(double time, float window_h, float ft)
{
    int hover_zone = MOUSE_INSIDE && MOUSE_Y >= window_h - 108.0f;
    double idle_for = time - api->get_last_activity(host);
    int visible = BAR_HOVERED || PBAR_DRAGGING || LIST_OPEN || idle_for < 2.6;
    float target = visible ? 1.0f : 0.0f;
    float speed = 5.0f * ft;
    BAR_ALPHA += (target - BAR_ALPHA) * (speed > 1.0f ? 1.0f : speed);

    BAR_HOVERED = hover_zone;
    if (BAR_HOVERED)
    {
        api->mark_plugin_ui_hover(host);
    }
}

/* 列表面板：滚轮 + 滑入动画 + 几何 + 悬停/点击 + 滚动限位（playlist_view_t 内聚） */
static void update_playlist_panel(float ft, float window_w, float window_h)
{
    (void)window_h;   /* 面板几何统一由 ui_layout_t 提供（按窗口尺寸每帧重算） */
    if (g_help_open)
    {
        g_ctx_open = 0;   /* 帮助层打开时列表不响应鼠标 */
        return;
    }

    if (!LIST_OPEN && (g_filter_mode || g_search_open))
    {
        search_context_close();
    }

    /* 搜索：输入焦点丢失（Esc/点击别处）即关闭；查询变化后重建匹配 */
    if (g_search_open)
    {
        if (!api->is_text_input_active(host))
        {
            g_search_open = 0;
            g_search_query[0] = '\0';
            g_search_match_count = 0;
            LIST_OPEN = 0;   /* 搜索结束一并收起列表，Tab 重新打开 */
        }
        else if (strcmp(g_search_query, g_search_last) != 0)
        {
            search_rebuild();
        }
    }
    if (LIST_OPEN && MOUSE_WHEEL != 0.0f)
    {
        LIST_SCROLL -= MOUSE_WHEEL * UI_ROW_H * 1.5f;
    }

    float list_target = LIST_OPEN ? 1.0f : 0.0f;
    float lk = 8.0f * ft;
    LIST_ANIM += (list_target - LIST_ANIM) * (lk > 1.0f ? 1.0f : lk);

    /* 面板几何（含滑入动画偏移）：交互与绘制共用，布局令牌在 ui_layout_t 内定义 */
    LIST_PANEL_W = g_layout.list_w;
    LIST_PANEL_H = g_layout.list_h;
    {
        float anim = LIST_ANIM * LIST_ANIM * (3.0f - 2.0f * LIST_ANIM);
        LIST_PANEL_X = (float)window_w - g_layout.list_inset - LIST_PANEL_W +
                       (LIST_PANEL_W + 2.0f * g_layout.list_inset) * (1.0f - anim);
    }
    LIST_PANEL_Y = g_layout.list_y;
    LIST_CONTENT_Y = g_layout.list_content_y;
    LIST_VISIBLE_ROWS = (int)((LIST_PANEL_H - g_layout.list_header_h) / UI_ROW_H) + 1;

    /* 列表内过滤：宿主结束文本输入（Esc）时自动关闭过滤；输入变化即重建匹配 */
    if (g_filter_mode && !g_test_query_active && !api->is_text_input_active(host))
    {
        g_filter_mode = 0;
        g_search_query[0] = '\0';
        g_search_match_count = 0;
        LIST_OPEN = 0;   /* 过滤结束一并收起列表，Tab 重新打开 */
        api->log_ex(host, YIA_LOG_INFO, "builtin_ui: 列表过滤关（Esc）");
    }
    if (g_filter_mode && strcmp(g_search_query, g_search_last) != 0)
    {
        snprintf(g_search_last, sizeof(g_search_last), "%s", g_search_query);
        search_rebuild();
        g_list_sel = g_search_match_count > 0 ? g_search_matches[0] : -1;
        LIST_SCROLL = 0;
    }
    int display_count = list_row_count();

    /* 列表总时长：曲目数变化才重算（45 次元数据查询只在加载/增删时发生） */
    if (g_list.duration_track_count != LIST_TRACK_COUNT)
    {
        g_list.duration_track_count = LIST_TRACK_COUNT;
        g_list.total_duration = 0.0f;
        for (int i = 0; i < LIST_TRACK_COUNT; i++)
        {
            yia_track_info_t total_info;
            if (api->get_track_info_at(host, i, &total_info) && total_info.duration > 0.0)
            {
                g_list.total_duration += (float)total_info.duration;
            }
        }
    }

    /* 悬停行 */
    LIST_HOVER = -1;
    if (LIST_OPEN && display_count > 0)
    {
        if (point_in(LIST_PANEL_X, LIST_PANEL_Y, LIST_PANEL_W, LIST_PANEL_H))
        {
            api->mark_plugin_ui_hover(host);
            int row = (int)((MOUSE_Y - LIST_CONTENT_Y + LIST_SCROLL) / UI_ROW_H);
            float row_y = LIST_CONTENT_Y + UI_ROW_H * (float)row - LIST_SCROLL;
            if (row >= 0 && row < display_count && MOUSE_Y < row_y + UI_ROW_H)
            {
                LIST_HOVER = row;
            }
        }

        /* 右键：行上打开操作菜单；面板外关闭 */
        if (api->get_mouse_right_pressed(host))
        {
            if (point_in(LIST_PANEL_X, LIST_PANEL_Y, LIST_PANEL_W, LIST_PANEL_H) &&
                MOUSE_Y >= LIST_CONTENT_Y)
            {
                int row = (int)((MOUSE_Y - LIST_CONTENT_Y + LIST_SCROLL) / UI_ROW_H);
                float row_y = LIST_CONTENT_Y + UI_ROW_H * (float)row - LIST_SCROLL;
                if (row >= 0 && row < display_count && MOUSE_Y < row_y + UI_ROW_H)
                {
                    int track = list_row_track(row);
                    g_ctx_open = 1;
                    g_ctx_row = track;
                    g_list_sel = row;
                    g_ctx_x = MOUSE_X / UI_SCALE;
                    g_ctx_y = MOUSE_Y / UI_SCALE;
                    api->mark_plugin_ui_hover(host);
                }
            }
            else
            {
                g_ctx_open = 0;
            }
        }

        /* 菜单矩形（像素）：菜单打开时，落在菜单上的左键交给 ui_menu 处理 */
        float menu_x = g_ctx_x * UI_SCALE;
        float menu_y = g_ctx_y * UI_SCALE;
        float menu_w = 200.0f * UI_SCALE;
        float menu_h = (4.0f * 32.0f + 8.0f) * UI_SCALE;
        int in_menu = g_ctx_open && point_in(menu_x, menu_y, menu_w, menu_h);

        /* 点击：行切歌；表头区关闭；滚动条列交给滚动条逻辑 */
        if (MOUSE_PRESSED && in_menu)
        {
            /* 菜单内部：由 ui_menu 在释放时判定选中 */
        }
        else if (MOUSE_PRESSED && point_in(LIST_PANEL_X, LIST_PANEL_Y, LIST_PANEL_W, LIST_PANEL_H))
        {
            g_ctx_open = 0;
            if (MOUSE_X >= LIST_PANEL_X + LIST_PANEL_W - 24.0f)
            {
                /* 滚动条列：不作为行点击 */
            }
            else if (MOUSE_Y >= LIST_CONTENT_Y)
            {
                int row_click = (int)((MOUSE_Y - LIST_CONTENT_Y + LIST_SCROLL) / UI_ROW_H);
                if (row_click >= 0 && row_click < display_count)
                {
                    /* 延迟到松开：区分「点击播放」与「按住拖拽排序」 */
                    multi_clear();
                    g_list_sel = row_click;
                    g_press_row = row_click;
                    g_drag_press_y = MOUSE_Y;
                    g_drag_active = 0;
                    g_drag_target = row_click;
                }
            }
            else
            {
                LIST_OPEN = 0;
            }
        }
        else if (MOUSE_PRESSED && LIST_OPEN)
        {
            if (g_ctx_open)
            {
                g_ctx_open = 0;
            }
            else
            {
                LIST_OPEN = 0;
            }
        }

        /* 行拖拽排序：按住移动超过阈值进入拖拽；松开时落位（过滤态禁用拖拽） */
        if (g_press_row >= 0)
        {
            if (MOUSE_LEFT)
            {
                if (!g_filter_mode && !g_drag_active && fabsf(MOUSE_Y - g_drag_press_y) > 8.0f * UI_SCALE)
                {
                    g_drag_active = 1;
                }
                if (g_drag_active)
                {
                    int target = (int)((MOUSE_Y - LIST_CONTENT_Y + LIST_SCROLL) / UI_ROW_H);
                    if (target < 0) target = 0;
                    if (target > display_count - 1) target = display_count - 1;
                    g_drag_target = target;
                    api->mark_plugin_ui_hover(host);
                }
            }
            else
            {
                if (g_drag_active && g_drag_target >= 0 && g_drag_target != g_press_row)
                {
                    int src_track = list_row_track(g_press_row);
                    int dst_track = list_row_track(g_drag_target);
                    if (src_track >= 0 && dst_track >= 0)
                    {
                        api->queue_move(host, src_track, dst_track);
                        g_list_sel = g_drag_target;
                        api->log_ex(host, YIA_LOG_INFO, "builtin_ui: 拖拽排序 %d -> %d",
                                    src_track + 1, dst_track + 1);
                    }
                }
                else if (!g_drag_active)
                {
                    int track = list_row_track(g_press_row);
                    if (track >= 0)
                    {
                        api->load_track(host, track, 1);
                    }
                }
                g_press_row = -1;
                g_drag_active = 0;
                g_drag_target = -1;
            }
        }
    }

    /* 滚动上限 */
    if (LIST_OPEN && display_count > 0)
    {
        float visible_height = LIST_PANEL_H - g_layout.list_header_h;
        float max_scroll = (float)display_count * UI_ROW_H - visible_height;
        if (max_scroll < 0.0f) max_scroll = 0.0f;
        if (LIST_SCROLL > max_scroll) LIST_SCROLL = max_scroll;
        if (LIST_SCROLL < 0.0f) LIST_SCROLL = 0.0f;
    }
}

/* 歌词动画：行定位 + 字形预热 + 滚动缓动 + 淡入（lyrics_view_t 内聚） */
static void update_lyrics_animation(float ft)
{
    int lyrics_count = api->get_lyrics_line_count(host);
    if (lyrics_count <= 0)
    {
        LYRICS_FADE = 0.0f;
        return;
    }

    double position = api->get_position(host) + api->get_lyrics_offset(host);
    int current = api->find_lyrics_line(host, position);
    LYRICS_CURRENT = current;

    /* 预热：当前行结束前 ~0.6s 预栅格化下一行各档字号字形。
       字形栅格化（FreeType）在主线程同步执行，换行动画的 0.42s 滚动期内
       连续出现新字号档会逐帧 miss 掉帧；提前预热后动画期零 miss。 */
    if (current >= 0 && current + 1 < lyrics_count)
    {
        double next_start = api->get_lyrics_line_time(host, current + 1);
        double advance = next_start - position;
        if (advance > 0.0 && advance < 0.6)
        {
            const char* next_text = api->get_lyrics_line_text(host, current + 1);
            if (next_text != NULL)
            {
                /* 行布局缓存：下一行只需预热基档字形，
                   布局创建（换行那帧）时全部命中，零 miss */
                api->measure_text(host, next_text, g_layout.lyric_base_size);
            }
        }
    }

    float line_index = current >= 0 ? (float)current : 0.0f;
    float target_scroll = line_index * LYRICS_LINE_HEIGHT;
    if (target_scroll != LYRICS_SCROLL_TARGET)
    {
        LYRICS_SCROLL_START = LYRICS_SCROLL;
        LYRICS_SCROLL_TARGET = target_scroll;
        LYRICS_SCROLL_T = 0.0f;
    }
    LYRICS_SCROLL_T += ft;
    float progress = LYRICS_SCROLL_T / 0.42f;
    if (progress > 1.0f) progress = 1.0f;
    float eased = progress * progress * (3.0f - 2.0f * progress);
    LYRICS_SCROLL = LYRICS_SCROLL_START +
                    (LYRICS_SCROLL_TARGET - LYRICS_SCROLL_START) * eased;

    float fade_target = api->get_state(host) == YIA_STATE_PLAYING ? 1.0f : 0.55f;
    float fk = 3.0f * ft;
    LYRICS_FADE += (fade_target - LYRICS_FADE) * (fk > 1.0f ? 1.0f : fk);
}

/* 无内嵌封面时的占位：黑胶唱片（不依赖字体字形） */
static void draw_album_placeholder(void)
{
    float size = g_layout.art_size;
    float cx = g_layout.art_x + size * 0.5f;
    float cy = g_layout.art_y + size * 0.5f;

    float disc[4];
    float groove[4];
    float label[4];
    float rim[4];
    float hole[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.10f, disc);
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.28f, groove);
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT_SOFT, 0.70f, label);
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.55f, rim);
    ui_theme_color(api, host, YIA_THEME_COLOR_SCRIM, 0.98f, hole);

    /* 唱片本体 + 两道纹路 + 外圈 + 中心标签 + 轴孔 */
    api->draw_circle(host, cx, cy, size * 0.36f, disc);
    api->draw_ring_arc(host, cx, cy, size * 0.205f, size * 0.215f, 0.0f, 360.0f, groove);
    api->draw_ring_arc(host, cx, cy, size * 0.275f, size * 0.285f, 0.0f, 360.0f, groove);
    api->draw_ring_arc(host, cx, cy, size * 0.335f, size * 0.35f, 0.0f, 360.0f, rim);
    api->draw_circle(host, cx, cy, size * 0.125f, label);
    api->draw_circle(host, cx, cy, size * 0.028f, hole);
}

/* 绘制编排（只做调度；各视图几何/缓存走组件宏） */
/* ---------- UI 节点回调（顶层界面） ---------- */

static void ui_node_backdrop(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    ui_backdrop_draw(api, host, &g_layout, g_ui_frame_time);
}
static void ui_node_visual(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    int center_overlay = g_settings_open || g_eq_open || g_fav_open;
    if (LIST_OPEN || center_overlay || g_help_open || g_lyrics_panel_open ||
        api->get_track_count(host) == 0)
    {
        return;
    }
    if (api->has_album_art(host))
    {
        float s = UI_SCALE;
        float x = g_layout.art_x;
        float y = g_layout.art_y;
        float size = g_layout.art_size;
        float shadow[4];
        ui_theme_color(api, host, YIA_THEME_COLOR_SHADOW, 0.45f, shadow);
        api->draw_rounded_rect(host, x - 3.0f * s, y - 3.0f * s,
                               size + 6.0f * s, size + 6.0f * s,
                               12.0f * s + 3.0f * s, shadow);
        api->draw_album_art_ex(host, x, y, size, size, 2);
        ui_debug_rect(api, host, x, y, size, size, "art");
    }
    else
    {
        draw_album_placeholder();
    }

    if (SPECTRUM_COUNT > 0)
    {
        switch (api->get_visual_style(host))
        {
        case 0: draw_spectrum_bars(g_ui_frame_time); break;
        case 1: draw_spectrum_comet(g_ui_frame_time); break;
        case 2: draw_waveform(); break;
        case 3: draw_spectrum_circular(g_ui_frame_time); break;
        default: break;
        }
    }
}

static void ui_node_empty(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    draw_empty_state();
}

static void ui_node_base(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    draw_bottom_scrim();
    update_progress_geometry();
    handle_progress_interaction(BAR_ALPHA);
    yia_track_info_t track;
    if (api->get_track_info(host, &track))
    {
        draw_bottom_bar(&track);
    }
    else
    {
        draw_bottom_bar(NULL);
    }
}

static void ui_node_playlist(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    draw_playlist();
    draw_search_bar();
}

static void ui_node_lyrics(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    draw_lyrics(NULL);
}

static void ui_node_window(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    draw_window_buttons();
}

static void ui_node_settings(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    draw_settings_panel();
}

static void ui_node_eq(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    draw_eq_panel();
}

static void ui_node_fav(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    draw_favorites_panel();
}

static void ui_node_info(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    draw_info_panel();
}

static void ui_node_history(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    draw_history_panel();
}

static void ui_node_toast(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    draw_toast();
}

static void ui_node_lyrics_panel(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    ui_panels_draw_lyrics(host, api, &g_layout, g_lyrics_panel_open, &g_lyrics_sel);
}

static void ui_node_help(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    ui_panels_draw_help(host, api, &g_layout, 1);
}

static void ui_node_min_click(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    api->minimize_window(host);
}

static void ui_node_close_click(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    api->request_quit(host);
}

static yia_ui_node_t* ui_make_node(int z, yia_ui_draw_fn draw, yia_ui_click_fn click)
{
    yia_ui_custom_desc_t d;
    memset(&d, 0, sizeof(d));
    d.base.size = (uint32_t)sizeof(d);
    d.base.version = YIA_UI_DESC_VERSION;
    d.base.type = YIA_UI_CUSTOM;
    d.base.z = z;
    d.draw = draw;
    d.click = click;
    return yia_ui_create(&g_ui_ctx, &d.base);
}
static void ui_node_debug(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{
    (void)ctx; (void)node; (void)user;
    float line[4];
    float legend[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_WARN, 0.55f, line);
    ui_theme_color(api, host, YIA_THEME_COLOR_WARN, 0.95f, legend);
    api->draw_line(host, 0.0f, 16.0f * UI_SCALE,
                   (float)g_layout.width, 16.0f * UI_SCALE, 1.0f, line);
    api->draw_line(host, 0.0f, g_layout.bar_y - 36.0f * UI_SCALE,
                   (float)g_layout.width, g_layout.bar_y - 36.0f * UI_SCALE, 1.0f, line);
    api->draw_text(host, 12.0f, 2.0f, "UI DEBUG", 9.0f, legend);
}

static void ui_sync(yia_ui_node_t* node, int visible, int animated)
{
    if (node != NULL && node->visible != (visible ? 1 : 0))
    {
        yia_ui_show(&g_ui_ctx, node, visible, animated);
    }
}

/* 绘制编排：更新节点动画 -> 同步可见性 -> 按 z 绘制整棵树 */
static void render_frame(double time)
{
    if (g_ui_root == NULL)
    {
        return;
    }

    double dt = time - g_ui_last_time;
    if (!(dt > 0.0) || dt > 0.25)
    {
        dt = 1.0 / 60.0;
    }
    g_ui_last_time = time;
    g_ui_frame_time = time;
    yia_ui_update(&g_ui_ctx, g_ui_root, (float)dt);

    int track_count = api->get_track_count(host);
    int center_overlay = g_settings_open || g_eq_open || g_fav_open;
    int hide_text_layers = center_overlay || g_help_open || g_history_open || g_lyrics_panel_open;

    int theme_now = api->get_theme(host);
    ui_sync(g_ui_backdrop, theme_now >= 1 && theme_now <= 4, 0);
    ui_sync(g_ui_visual, track_count > 0, 0);
    ui_sync(g_ui_empty, track_count == 0, 1);
    ui_sync(g_ui_base, track_count > 0 && !g_help_open && !g_lyrics_panel_open, 0);
    ui_sync(g_ui_playlist, !g_help_open, 0);
    ui_sync(g_ui_lyrics, !LIST_OPEN && !hide_text_layers, 0);
    ui_sync(g_ui_window, 1, 0);
    {
        float s = UI_SCALE;
        float size = 26.0f * s;
        float gap = 6.0f * s;
        float close_x = (float)g_layout.width - 16.0f * s - size;
        float min_x = close_x - size - gap;
        float wy = 18.0f * s;
        if (g_ui_win_min != NULL) yia_ui_set_rect(g_ui_win_min, min_x, wy, size, size);
        if (g_ui_win_close != NULL) yia_ui_set_rect(g_ui_win_close, close_x, wy, size, size);
        int win_visible = !LIST_OPEN && !any_overlay_open();
        ui_sync(g_ui_win_min, win_visible, 0);
        ui_sync(g_ui_win_close, win_visible, 0);
    }
    ui_sync(g_ui_settings, g_settings_open, 1);
    ui_sync(g_ui_eq, g_eq_open, 1);
    ui_sync(g_ui_fav, g_fav_open, 1);
    ui_sync(g_ui_info, g_info_open, 1);
    ui_sync(g_ui_history, g_history_open, 1);
    ui_sync(g_ui_toast, !g_help_open && !g_lyrics_panel_open, 0);
    ui_sync(g_ui_lyrics_panel, g_lyrics_panel_open, 1);
    ui_sync(g_ui_help, g_help_open, 1);
    ui_sync(g_ui_debug, ui_debug_on(), 0);

    /* 模态浮层覆盖全屏：命中测试阻断下层，点击面板外不会误触底栏/列表 */
    yia_ui_node_t* modals[] = { g_ui_settings, g_ui_eq, g_ui_fav, g_ui_info,
                              g_ui_history, g_ui_help, g_ui_lyrics_panel };
    for (size_t mi = 0; mi < sizeof(modals) / sizeof(modals[0]); mi++)
    {
        if (modals[mi] != NULL && modals[mi]->visible)
        {
            modals[mi]->modal = 1;
            yia_ui_set_rect(modals[mi], 0.0f, 0.0f,
                            (float)g_layout.width, (float)g_layout.height);
        }
    }

    if (MOUSE_PRESSED && MOUSE_INSIDE)
    {
        yia_ui_click(&g_ui_ctx, g_ui_root, MOUSE_X, MOUSE_Y);
    }

    yia_ui_draw(&g_ui_ctx, g_ui_root);
}

/* ---------- 主绘制（编排：update 各组件 -> render） ---------- */

static void on_draw(void* userdata, void* host_ptr, float window_w, float window_h, double time)
{
    (void)userdata;
    (void)host_ptr;

    /* 截图/自动化辅助：YIA_UI_OPEN=help|settings|eq|favorites|history|lyrics|list
       启动后直接打开对应面板，便于无键盘焦点时做遮挡截图矩阵。 */
    static int open_applied;
    if (!open_applied)
    {
        const char* open = getenv("YIA_UI_OPEN");
        if (open != NULL && open[0] != '\0')
        {
            if (strcmp(open, "help") == 0) g_help_open = 1;
            else if (strcmp(open, "settings") == 0) g_settings_open = 1;
            else if (strcmp(open, "eq") == 0) g_eq_open = 1;
            else if (strcmp(open, "favorites") == 0) g_fav_open = 1;
            else if (strcmp(open, "history") == 0) g_history_open = 1;
            else if (strcmp(open, "lyrics") == 0) g_lyrics_panel_open = 1;
            else if (strcmp(open, "list") == 0) LIST_OPEN = 1;
        }
        open_applied = 1;
    }
    /* 截图/自动化辅助：YIA_UI_QUERY 预置过滤查询（无键盘焦点也能看到过滤结果与高亮） */
    static int test_query_applied;
    if (!test_query_applied)
    {
        const char* query = ui_test_query();
        if (query[0] != '\0')
        {
            snprintf(g_search_query, sizeof(g_search_query), "%s", query);
            g_search_last[0] = '\0';
            LIST_OPEN = 1;
            g_filter_mode = 1;
            g_test_query_active = 1;
            search_rebuild();
            g_search_sel = 0;
            g_list_sel = g_search_match_count > 0 ? g_search_matches[0] : -1;
            list_scroll_center(g_list_sel >= 0 ? g_list_sel : 0);
            api->log_ex(host, YIA_LOG_INFO, "builtin_ui: 测试查询 '%s' -> %d 条",
                        query, g_search_match_count);
        }
        test_query_applied = 1;
    }

    float ft = update_frame_common(time, window_w, window_h);
    ui_theme_advance(ft);
    if (g_mini_mode)
    {
        (void)ft;
        ui_mini_action_t mini_action;
        ui_panels_draw_mini(host, api, &mini_action);
        if (mini_action.quit)
        {
            api->request_quit(host);
        }
        else if (mini_action.restore)
        {
            mini_exit();
        }
        else if (mini_action.toggle_pause)
        {
            api->toggle_pause(host);
        }
        return;
    }
    update_bottom_bar_hover(time, window_h, ft);
    update_playlist_panel(ft, window_w, window_h);
    update_lyrics_animation(ft);
    render_frame(time);
}

/* ---------- 生命周期 ---------- */

static void* create(const yia_host_api_t* host_api, void* host_ptr, uint32_t host_api_size)
{
    if (host_api_size < (uint32_t)sizeof(yia_host_api_t))
    {
        return NULL;
    }
    api = host_api;
    host = host_ptr;
    if (api->config_get != NULL)
    {
        const char* fx = api->config_get(host, "builtin_ui.lyrics_fx", "1");
        if (fx != NULL)
        {
            g_lyrics_fx = SDL_atoi(fx);
            if (g_lyrics_fx < 0 || g_lyrics_fx > 5)
            {
                g_lyrics_fx = 1;
            }
        }
    }
    ui_layout_update(&g_layout, 1280.0f, 800.0f);   /* 首帧前先给出安全几何 */

    g_ui_ctx.api = api;
    g_ui_ctx.host = host;
    g_ui_root = ui_make_node(0, NULL, NULL);
    if (g_ui_root == NULL)
    {
        return NULL;
    }

#define YIA_UI_NODE(var, z, cb)                             \
    do {                                                    \
        var = ui_make_node((z), (cb), NULL);  \
        if (var != NULL) {                                  \
            yia_ui_set_visible(var, 0);                     \
            yia_ui_add_child(g_ui_root, var);               \
        }                                                   \
    } while (0)

    YIA_UI_NODE(g_ui_backdrop, 40, ui_node_backdrop);
    YIA_UI_NODE(g_ui_visual, 50, ui_node_visual);
    YIA_UI_NODE(g_ui_empty, 100, ui_node_empty);
    YIA_UI_NODE(g_ui_base, 150, ui_node_base);
    YIA_UI_NODE(g_ui_lyrics, 180, ui_node_lyrics);
    YIA_UI_NODE(g_ui_playlist, 200, ui_node_playlist);
    YIA_UI_NODE(g_ui_lyrics_panel, 600, ui_node_lyrics_panel);
    YIA_UI_NODE(g_ui_settings, 700, ui_node_settings);
    YIA_UI_NODE(g_ui_eq, 700, ui_node_eq);
    YIA_UI_NODE(g_ui_fav, 700, ui_node_fav);
    YIA_UI_NODE(g_ui_info, 700, ui_node_info);
    YIA_UI_NODE(g_ui_history, 700, ui_node_history);
    YIA_UI_NODE(g_ui_help, 750, ui_node_help);
    YIA_UI_NODE(g_ui_toast, 800, ui_node_toast);
    YIA_UI_NODE(g_ui_window, 900, ui_node_window);
    g_ui_win_min = ui_make_node(901, NULL, ui_node_min_click);
    g_ui_win_close = ui_make_node(901, NULL, ui_node_close_click);
    YIA_UI_NODE(g_ui_debug, 950, ui_node_debug);
#undef YIA_UI_NODE

    return &api;
}

static void destroy(void* userdata)
{
    (void)userdata;
    if (g_ui_root != NULL)
    {
        yia_ui_destroy(&g_ui_ctx, g_ui_root);
        g_ui_root = NULL;
        g_ui_backdrop = g_ui_visual = g_ui_empty = g_ui_base = g_ui_playlist = g_ui_lyrics = NULL;
        g_ui_window = g_ui_settings = g_ui_eq = g_ui_fav = NULL;
        g_ui_info = g_ui_history = g_ui_toast = g_ui_lyrics_panel = NULL;
        g_ui_help = g_ui_debug = NULL;
    }
    for (int i = 0; i < 5; i++)
    {
        if (LYRICS_SLOTS[i].layout != NULL && api != NULL && host != NULL)
        {
            api->line_layout_destroy(host, LYRICS_SLOTS[i].layout);
        }
        LYRICS_SLOTS[i].layout = NULL;
        LYRICS_SLOTS[i].text[0] = '\0';
        LYRICS_SLOTS[i].max_width = 0.0f;
    }
    api = NULL;
    host = NULL;
}

YIA_PLUGIN_EXPORT const yia_plugin_desc_t* yia_plugin_query(uint32_t host_api_version)
{
    static yia_plugin_desc_t desc;

    if (host_api_version != YIA_PLUGIN_API_VERSION)
    {
        return NULL;
    }

    desc.api_version = YIA_PLUGIN_API_VERSION;
    desc.name = "builtin_ui";
    desc.version = "1.0.0";
    desc.author = "yiamusic";
    desc.description = "内置界面：进度线/列表/歌词/频谱视觉/提示渲染与鼠标交互";
    desc.priority = 0;
    desc.create = create;
    desc.destroy = destroy;
    desc.cbs.on_event = on_event;
    desc.cbs.on_metadata = on_metadata;
    desc.cbs.on_key = on_key;
    desc.cbs.on_spectrum = on_spectrum;
    desc.cbs.on_background = NULL;   /* 内置背景由宿主管线提供；插件可自定义 */
    desc.cbs.on_draw = on_draw;
    return &desc;
}

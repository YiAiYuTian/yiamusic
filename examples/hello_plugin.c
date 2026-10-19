#include "../sdk/yia_plugin.h"

#include <stdio.h>
#include <string.h>
#include <math.h>

/*
 * 示例插件：SDK 全能力演示（视觉演示默认关闭，见下）
 * ===== 常开（无视觉输出）=====
 * - on_event：曲目切换 toast / STARTUP 日志 / 热键命令 / 状态事件日志
 * - on_metadata：切歌 / 无缝接歌后的完整元数据日志
 * - on_spectrum：每帧频谱采集（供 show_demos=1 时的迷你频谱）
 * - on_key：K 键拦截问候；数字键触发功能演示：
 *     1 = queue_shuffle（队列随机播放）  2 = 队列信息 toast
 *     3 = open_url 网络流接入演示        4 = EQ 低频段 +3dB 切换
 * - DSP 处理点：create 时注册（旁通+计数日志，演示 register_dsp 接线）
 * - 热键：R = 播放历史（含音频格式）、E = 保存 EQ 预设
 * - 事件：FAVORITE_CHANGED / EQ_CHANGED / SPEED_CHANGED / CONFIG_RELOAD 日志
 * ===== 视觉演示（hello.show_demos = 1 开启，默认 0）=====
 * 右上区域一列：v8 纹理渐变块 / v9 插件 Shader 脉冲 / v11 主题色+文案 /
 * 绘制 API 全家桶（quad/rounded/circle/triangle/gradient/ring/outline/text 变体）/
 * UI 组件（button/checkbox/slider/progress_bar/badge/menu/text_input）/
 * 封面 draw_album_art_ex / line_layout 歌词布局 / 迷你频谱
 */

static const yia_host_api_t* g_api = NULL;
static void* g_host = NULL;

static const char* loop_name(int mode)
{
    switch (mode)
    {
    case YIA_LOOP_ALL:    return "列表循环";
    case YIA_LOOP_ONE:    return "单曲循环";
    case YIA_LOOP_RANDOM: return "随机播放";
    default:              return "不循环";
    }
}

/* ---------- 视觉演示开关（持久化 plugins/plugins.cfg） ---------- */
static int demos_enabled(void)
{
    const char* v = g_api->config_get(g_host, "hello.show_demos", "0");
    return v != NULL && v[0] == '1';
}

/* ---------- 事件 ---------- */
static void on_event(void* userdata, int event, const void* data)
{
    (void)userdata;

    switch (event)
    {
    case YIA_EVENT_STARTUP:
        g_api->log_ex(g_host, YIA_LOG_INFO, "hello 插件就绪（日志经宿主 api；K 键惊喜；1-4 数字键功能演示）");
        break;

    case YIA_EVENT_TRACK_START:
        if (data != NULL)
        {
            const yia_track_info_t* track = (const yia_track_info_t*)data;
            char message[320];
            snprintf(message, sizeof(message), "正在播放：%s", track->title);
            g_api->toast(g_host, message);
        }
        {
            yia_play_entry_t history[8];
            int n = g_api->get_play_history(g_host, history, 8);
            int bit_rate = 0, sample_rate = 0, channels = 0;
            const char* codec = NULL;
            g_api->get_audio_format(g_host, &bit_rate, &sample_rate, &channels, &codec);
            g_api->log_ex(g_host, YIA_LOG_INFO,
                         "hello: 播放历史 %d 条；格式 %s %dHz %dch%s%s",
                         n,
                         codec != NULL && codec[0] != '\0' ? codec : "?",
                         sample_rate, channels,
                         bit_rate > 0 ? " " : "", bit_rate > 0 ? "?" : "");
        }
        break;

    case YIA_EVENT_HOTKEY:
    {
        const int* cmd = (const int*)data;
        if (cmd != NULL && *cmd == 1)
        {
            yia_play_entry_t history[8];
            int n = g_api->get_play_history(g_host, history, 8);
            char message[512];
            if (n > 0)
            {
                const char* last = history[0].path != NULL ? history[0].path : "?";
                const char* slash = NULL;
                for (const char* q = last; *q != '\0'; q++)
                {
                    if (*q == '/' || *q == '\\')
                    {
                        slash = q;
                    }
                }
                snprintf(message, sizeof(message), "最近播放（共 %d 条）：%s",
                         n, slash != NULL ? slash + 1 : last);
            }
            else
            {
                snprintf(message, sizeof(message), "还没有播放历史");
            }
            g_api->toast(g_host, message);
        }
        else if (cmd != NULL && *cmd == 2)
        {
            g_api->eq_save_preset(g_host, "hello_demo");
            g_api->toast(g_host, "已保存 EQ 预设 hello_demo（可在插件里再 load）");
        }
        break;
    }

    case YIA_EVENT_FAVORITE_CHANGED:
        g_api->log_ex(g_host, YIA_LOG_INFO, "hello: 收藏状态变化");
        break;
    case YIA_EVENT_EQ_CHANGED:
        g_api->log_ex(g_host, YIA_LOG_INFO, "hello: EQ 变化");
        break;
    case YIA_EVENT_SPEED_CHANGED:
    {
        const float* spd = (const float*)data;
        g_api->log_ex(g_host, YIA_LOG_INFO, "hello: 倍速 %.2fx", spd != NULL ? *spd : 1.0f);
        break;
    }
    case YIA_EVENT_CONFIG_RELOAD:
        g_api->log_ex(g_host, YIA_LOG_INFO, "hello: 配置重载");
        break;

    default:
        break;
    }
}

/* ---------- 元数据 ---------- */
static void on_metadata(void* userdata, const yia_track_info_t* info)
{
    (void)userdata;
    if (info == NULL)
    {
        return;
    }
    g_api->log_ex(g_host, YIA_LOG_INFO,
                 "hello 插件收到元数据：%s — %s（第 %d/%d 首，%.0fs）",
                 info->title,
                 info->artist != NULL && info->artist[0] != '\0' ? info->artist : "未知艺术家",
                 info->index + 1, info->count, info->duration);
}

/* ---------- 频谱采集 ---------- */
static float g_spectrum_bars[256];
static int g_spectrum_count = 0;
static float g_spectrum_energy = 0.0f;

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
        memcpy(g_spectrum_bars, bars, (size_t)bar_count * sizeof(float));
    }
    g_spectrum_count = bar_count;
    g_spectrum_energy = energy;
}

/* ---------- DSP 处理点演示（旁通 + 低频计数日志；解码线程实时约束） ---------- */
static int g_dsp_calls = 0;

static void demo_dsp(void* userdata, float* frames, int frame_count)
{
    (void)userdata;
    (void)frames;
    g_dsp_calls += frame_count;
    if (g_dsp_calls > 44100 * 30)   /* 约每 30 秒 log 一次，避免刷屏 */
    {
        g_dsp_calls = 0;
        g_api->log_ex(g_host, YIA_LOG_INFO, "hello: DSP 处理点回调生效（旁通）");
    }
}

/* ---------- 按键演示 ---------- */
static int on_key(void* userdata, int key, int scancode, int mod, int repeat)
{
    (void)userdata;
    (void)scancode;
    (void)mod;
    (void)repeat;

    if (key == 'k' || key == 'K')
    {
        g_api->log_ex(g_host, YIA_LOG_DEBUG, "插件拦截了一次 K 键");
        g_api->toast(g_host, "你好！这条消息来自 hello_plugin（K 键已被插件拦截）");
        return 1;
    }

    switch (key)
    {
    case '1':   /* 队列随机播放 */
        g_api->queue_shuffle(g_host);
        g_api->toast(g_host, "hello: queue_shuffle 已执行（随机播放队列）");
        return 1;
    case '2':   /* 队列信息 */
    {
        char msg[160];
        snprintf(msg, sizeof(msg), "hello: 队列 %d 首，当前第 %d 首",
                 g_api->get_track_count(g_host), g_api->get_current_index(g_host) + 1);
        g_api->toast(g_host, msg);
        return 1;
    }
    case '3':   /* open_url 网络流接入演示 */
        /* 把下面的 URL 换成真实流媒体地址（如电台/直播直链）即可播放；
           空串时只演示接入路径，不发起网络请求。 */
        g_api->open_url(g_host, "");
        g_api->toast(g_host, "hello: open_url 已接入宿主（URL 见 hello 源码 demo_open_url）");
        return 1;
    case '4':   /* EQ 低频段演示 */
    {
        float gain = g_api->get_eq_gain(g_host, 0);
        g_api->set_eq_gain(g_host, 0, gain > 0.5f ? 0.0f : 3.0f);
        g_api->toast(g_host, gain > 0.5f ? "hello: 低频段 EQ 复位 0dB" : "hello: 低频段 EQ +3dB");
        return 1;
    }
    default:
        break;
    }
    return 0;
}

/* ================= 视觉演示（hello.show_demos=1） ================= */

static void* g_demo_texture = NULL;   /* v8 */
static int g_demo_shader = -1;         /* v9 */
static void* g_demo_layout = NULL;     /* line_layout 歌词布局演示 */

static const char* DEMO_FS =
    "cbuffer YIA_UB : register(b0, space3)\n"
    "{\n"
    " float4 u_rect;\n"
    " float4 u_resolution;\n"
    " float4 u_time_energy;\n"
    "}\n"
    "float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target\n"
    "{\n"
    " float pulse = 0.5f + 0.5f * sin(u_time_energy.x * 3.0f);\n"
    " float3 c = float3(uv.x * pulse, uv.y, 0.4f + 0.6f * u_time_energy.y);\n"
    " return float4(c, 0.55f);\n"
    "}\n";

static int g_eq_checked = 0;          /* 组件演示：EQ 启用复选框 */
static float g_eq_slider_prev = 0.0f; /* 组件演示：EQ 滑杆上次值（值变才 set） */
static int g_menu_open = 0;           /* 组件演示：右键菜单可见 */

static void draw_demos(float window_w, float window_h)
{
    /* 右侧演示列（避开 builtin_ui 底部进度与左侧列表） */
    float s = (float)window_w / 1280.0f;
    if (s < 0.85f) s = 0.85f;
    if (s > 1.8f) s = 1.8f;
    float x = window_w - 300.0f * s;
    float y = 30.0f * s;
    const float* accent = g_api->get_theme_color(g_host, YIA_THEME_COLOR_ACCENT);
    const float* dim = g_api->get_theme_color(g_host, YIA_THEME_COLOR_DIM);
    const float* text = g_api->get_theme_color(g_host, YIA_THEME_COLOR_TEXT);

    /* v8 纹理渐变块 */
    if (g_demo_texture != NULL)
    {
        g_api->draw_texture(g_host, g_demo_texture, x, y, 56.0f * s, 56.0f * s, 0.9f);
    }
    /* v11 主题色小方块 + 文案 */
    g_api->draw_quad(g_host, x + 64.0f * s, y, 56.0f * s, 56.0f * s, accent);
    g_api->draw_text(g_host, x + 130.0f * s, y + 10.0f * s,
                     g_api->get_ui_text(g_host, "theme"), 14.0f * s, text);
    g_api->draw_text(g_host, x + 130.0f * s, y + 30.0f * s,
                     g_api->get_ui_text(g_host, "playlist"), 14.0f * s, dim);
    y += 66.0f * s;

    /* v9 插件 Shader 脉冲 */
    if (g_demo_shader >= 0)
    {
        g_api->draw_plugin_shader(g_host, g_demo_shader, x, y, 120.0f * s, 90.0f * s);
        y += 100.0f * s;
    }

    /* 绘制 API 全家桶一行 */
    float cy = y + 16.0f * s;
    float cw = 22.0f * s;
    float cx = x;
    g_api->draw_quad(g_host, cx, cy, cw, cw, accent);                    cx += cw + 6.0f * s;
    g_api->draw_rounded_rect(g_host, cx, cy, cw, cw, 6.0f * s, accent);  cx += cw + 6.0f * s;
    g_api->draw_circle(g_host, cx + cw * 0.5f, cy + cw * 0.5f, cw * 0.45f, accent); cx += cw + 6.0f * s;
    g_api->draw_triangle(g_host, cx, cy, cx + cw, cy, cx + cw * 0.5f, cy + cw, accent); cx += cw + 6.0f * s;
    {
        float grad[2][4] = { { 1.0f, 0.7f, 0.4f, 0.9f }, { 0.4f, 0.6f, 1.0f, 0.9f } };
        g_api->draw_gradient_quad(g_host, cx, cy, cw, cw, grad[0], grad[1]); cx += cw + 6.0f * s;
    }
    g_api->draw_ring_arc(g_host, cx + cw * 0.5f, cy + cw * 0.5f, cw * 0.3f, cw * 0.5f, 0.0f, 3.14159f * 1.3f, accent); cx += cw + 6.0f * s;
    g_api->draw_rect_outline(g_host, cx, cy, cw, cw, 2.0f, accent);       cx += cw + 6.0f * s;
    g_api->draw_text_ellipsized(g_host, cx, cy, "ellipsized long text...", 13.0f * s, text, 60.0f * s);
    y += 48.0f * s;

    /* UI 组件演示 */
    int next = g_api->ui_button(g_host, 9001, x, y, 100.0f * s, 26.0f * s, "下一首");
    if (next)
    {
        g_api->next_track(g_host);
    }
    y += 34.0f * s;
    g_api->ui_checkbox(g_host, 9002, x, y, "EQ 启用", &g_eq_checked);
    if (g_eq_checked)
    {
        g_api->set_eq_gain(g_host, 1, 2.0f);
    }
    y += 26.0f * s;
    float eq0 = g_api->ui_slider(g_host, 9003, x, y, 160.0f * s, g_api->get_eq_gain(g_host, 2), -12.0f, 12.0f);
    if (eq0 != g_eq_slider_prev)
    {
        g_api->set_eq_gain(g_host, 2, eq0);
        g_eq_slider_prev = eq0;
    }
    y += 30.0f * s;
    {
        double dur = g_api->get_duration(g_host);
        double pos = g_api->get_position(g_host);
        float ratio = dur > 0.01 ? (float)(pos / dur) : 0.0f;
        if (ratio > 1.0f) ratio = 1.0f;
        if (ratio < 0.0f) ratio = 0.0f;
        g_api->ui_progress_bar(g_host, x, y, 160.0f * s, ratio, accent);
        y += 14.0f * s;
        char badge[96];
        snprintf(badge, sizeof(badge), "%s %.2fx", loop_name(g_api->get_loop_mode(g_host)), g_api->get_speed(g_host));
        g_api->ui_badge(g_host, x, y, badge, text);
        y += 24.0f * s;
    }

    /* 右键菜单演示 */
    float mx = 0.0f, my = 0.0f;
    int inside = 0;
    g_api->get_mouse_state(g_host, &mx, &my, &inside);
    if (g_api->get_mouse_right_pressed(g_host))
    {
        g_menu_open = 1;
    }
    if (g_menu_open)
    {
        static const char* items[] = { "加入收藏", "下一首", "暂停/继续" };
        int hit = g_api->ui_menu(g_host, 9004, mx, my, items, 3);
        if (hit == 0)
        {
            g_api->toggle_favorite(g_host, g_api->get_current_index(g_host));
        }
        else if (hit == 1)
        {
            g_api->next_track(g_host);
        }
        else if (hit == 2)
        {
            g_api->toggle_pause(g_host);
        }
        if (hit >= 0)
        {
            g_menu_open = 0;
        }
    }


    /* 封面演示 */
    if (g_api->has_album_art(g_host))
    {
        g_api->draw_album_art_ex(g_host, x, y, 56.0f * s, 56.0f * s, 2);
    }
    y += 66.0f * s;

    /* line_layout 歌词布局演示（上一行灰 / 当前行白，动画仅 scale） */
    if (g_demo_layout != NULL)
    {
        float lw = g_api->line_layout_width(g_host, g_demo_layout);
        g_api->line_layout_draw(g_host, g_demo_layout, x, y, 1.0f, dim);
        (void)lw;
    }

    /* 迷你频谱 */
    if (g_spectrum_count > 0)
    {
        int show_count = g_spectrum_count < 40 ? g_spectrum_count : 40;
        float slot = 3.0f;
        float sx = window_w - slot * (float)show_count - 16.0f;
        float sy = window_h - 150.0f;
        for (int i = 0; i < show_count; i++)
        {
            float h = 2.0f + g_spectrum_bars[i] * 30.0f;
            g_api->draw_quad(g_host, sx + slot * (float)i, sy - h, 2.0f, h, accent);
        }
    }
}

static void on_draw(void* userdata, void* host, float window_w, float window_h, double time)
{
    (void)userdata;
    (void)host;
    (void)time;

    if (demos_enabled())
    {
        draw_demos(window_w, window_h);
    }
}

/* ---------- 生命周期 ---------- */
static void* create(const yia_host_api_t* api, void* host, uint32_t host_api_size)
{
    if (host_api_size < (uint32_t)sizeof(yia_host_api_t))
    {
        return NULL;
    }
    g_api = api;
    g_host = host;

    /* v8：插件纹理（64x64 暖色渐变） */
    {
        unsigned char px[64 * 64 * 4];
        for (int y = 0; y < 64; y++)
        {
            for (int x = 0; x < 64; x++)
            {
                int i = (y * 64 + x) * 4;
                px[i + 0] = (unsigned char)(120 + x * 2);
                px[i + 1] = (unsigned char)(80 + y);
                px[i + 2] = (unsigned char)(40 + (x + y) / 2);
                px[i + 3] = 255;
            }
        }
        g_demo_texture = g_api->create_texture(g_host, 64, 64, px);
        if (g_demo_texture != NULL)
        {
            g_api->log_ex(g_host, YIA_LOG_INFO, "hello: 插件纹理创建成功（v8）");
        }
    }

    /* v9：插件 Shader（片元自定义，顶点宿主内置） */
    g_demo_shader = g_api->create_plugin_shader(g_host, DEMO_FS);
    if (g_demo_shader >= 0)
    {
        g_api->log_ex(g_host, YIA_LOG_INFO, "hello: 插件 Shader 创建成功 id=%d（v9）", g_demo_shader);
    }

    /* line_layout 歌词布局演示 */
    g_demo_layout = g_api->line_layout_create(g_host, "我们的爱 - F.I.R.", 16.0f, 0, 320.0f);

    /* v7：注册视觉风格（V 键循环） */
    int style_id = g_api->register_visual_style(g_host, "hello 脉冲");
    if (style_id >= 0)
    {
        g_api->log_ex(g_host, YIA_LOG_INFO, "hello: 已注册视觉风格 id=%d", style_id);
    }

    /* 热键：R = 播放历史 / 格式，E = 保存 EQ 预设 */
    if (g_api->register_hotkey(g_host, 'r', 0, 1))
    {
        g_api->toast(g_host, "hello: R 键已注册为「播放历史」（v7 热键）");
    }
    if (g_api->register_hotkey(g_host, 'e', 0, 2))
    {
        g_api->toast(g_host, "hello: E 键已注册为「保存 EQ 预设」（v7）");
    }

    /* DSP 处理点：解码线程回调（旁通 + 计数日志） */
    g_api->register_dsp(g_host, demo_dsp, NULL);

    return &g_api;
}

static void destroy(void* userdata)
{
    (void)userdata;
    if (g_api != NULL && g_host != NULL)
    {
        if (g_demo_texture != NULL)
        {
            g_api->destroy_texture(g_host, g_demo_texture);
        }
        if (g_demo_shader >= 0)
        {
            g_api->destroy_plugin_shader(g_host, g_demo_shader);
        }
        if (g_demo_layout != NULL)
        {
            g_api->line_layout_destroy(g_host, g_demo_layout);
        }
    }
    g_demo_texture = NULL;
    g_demo_shader = -1;
    g_demo_layout = NULL;
    g_api = NULL;
    g_host = NULL;
}

YIA_PLUGIN_EXPORT const yia_plugin_desc_t* yia_plugin_query(uint32_t host_api_version)
{
    static yia_plugin_desc_t desc;

    if (host_api_version != YIA_PLUGIN_API_VERSION)
    {
        return NULL;
    }

    desc.api_version = YIA_PLUGIN_API_VERSION;
    desc.name = "hello_plugin";
    desc.version = "3.0.0";
    desc.author = "yiamusic";
    desc.description = "SDK 全能力演示：事件/元数据/频谱/热键/DSP/队列/EQ/open_url（常开）+ 纹理/Shader/主题/绘制API/UI组件/封面/line_layout（hello.show_demos=1）";
    desc.priority = 100;
    desc.create = create;
    desc.destroy = destroy;
    desc.cbs.on_event = on_event;
    desc.cbs.on_metadata = on_metadata;
    desc.cbs.on_key = on_key;
    desc.cbs.on_draw = on_draw;
    desc.cbs.on_spectrum = on_spectrum;
    desc.cbs.on_background = NULL;   /* 不覆盖宿主背景 */
    return &desc;
}

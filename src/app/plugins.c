#include "app/plugins.h"
#include "utils/logger.h"
#include "utils/memory.h"
#include "app/app.h"
#include "app/theme.h"
#include "app/desktop_lyrics.h"
#include "app/track_meta.h"
#include "app/window_frame.h"
#include "render/render_gpu.h"
#include "render/render_text.h"
#include "audio/audio_fft.h"
#include "audio/audio_player.h"
#include "audio/lyrics.h"
#include "config/config.h"
#include "utils/utils.h"
#include "yia_plugin.h"

#ifdef _WIN32
#define YIA_PLUGIN_GLOB "*.dll"
#define YIA_BUILTIN_UI_FILE "builtin_ui.dll"
#else
#define YIA_PLUGIN_GLOB "*.so"
#define YIA_BUILTIN_UI_FILE "builtin_ui.so"
#endif

#include <math.h>
#include <stdarg.h>
#include <stdio.h>

#ifdef _MSC_VER
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

/*
 * 加载流程（任一步失败即放弃该 DLL 并记录日志）：
 *   SDL_LoadObject -> 查找 yia_plugin_query -> 版本校验 ->
 *   create() 创建实例 -> 挂入回调链（按 priority 升序）
 * 回调全程经 SEH 包裹（MSVC）：插件回调内崩溃会禁用该 DLL 而不是带崩宿主。
 */

#define YIA_MAX_PLUGINS 32

struct loaded_plugin_s
{
    char file_name[128];
    SDL_SharedObject* handle;
    yia_plugin_desc_t* desc;
    void* userdata;
    int enabled;
};

struct plugin_cfg_entry_s
{
    char* key;
    char* value;
};

struct plugin_system_s
{
    struct loaded_plugin_s items[YIA_MAX_PLUGINS];
    int count;
    struct app_context_s* app;
    struct yia_host_api_s host_api;

    /* 插件共享配置（v3：key=value，持久化 plugins/plugins.cfg，主线程访问） */
    struct plugin_cfg_entry_s* cfg_entries;
    int cfg_count;
    int cfg_capacity;
    char cfg_path[YIA_UTILS_MAX_PATH];
};

static struct plugin_system_s g_plugins;

/* ---------- SEH 崩溃隔离（MSVC / Windows） ---------- */

#ifdef _MSC_VER
static int crash_disable(struct loaded_plugin_s* plugin, const char* callback, unsigned long code)
{
    plugin->enabled = 0;
    LOG_INFO("plugin: 插件 %s 在回调 %s 中崩溃（代码 0x%08lX），已禁用该 DLL",

            plugin->file_name, callback, code);
    return EXCEPTION_EXECUTE_HANDLER;
}

#define YIA_SAFE_BEGIN(plugin, callback) __try {
#define YIA_SAFE_END(plugin, callback) } \
    __except (crash_disable(plugin, callback, GetExceptionCode())) {}
#else
#define YIA_SAFE_BEGIN(plugin, callback)
#define YIA_SAFE_END(plugin, callback)
#endif

/* ---------- 插件共享配置（plugins/plugins.cfg） ---------- */

#define YIA_PLUGIN_CFG_MAX_ENTRIES 64

/* 全部条目写回文件：先写 .tmp 再改名（原子），避免崩溃留下半截配置 */
static void plugin_cfg_flush(void)
{
    if (g_plugins.cfg_path[0] == '\0')
    {
        return;
    }
    char tmp_path[YIA_UTILS_MAX_PATH];
    SDL_snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", g_plugins.cfg_path);

    SDL_IOStream* io = SDL_IOFromFile(tmp_path, "w");
    if (io == NULL)
    {
        LOG_WARN("plugin: 无法写入配置 %s: %s", g_plugins.cfg_path, SDL_GetError());

        return;
    }
    for (int i = 0; i < g_plugins.cfg_count; i++)
    {
        char line[YIA_UTILS_MAX_PATH + 64];
        int written = SDL_snprintf(line, sizeof(line), "%s=%s\n",
                                   g_plugins.cfg_entries[i].key, g_plugins.cfg_entries[i].value);
        if (written > 0)
        {
            SDL_WriteIO(io, line, (size_t)written);
        }
    }
    SDL_CloseIO(io);
    if (!SDL_RenamePath(tmp_path, g_plugins.cfg_path))
    {
        LOG_WARN("plugin: 配置改名失败 %s: %s", g_plugins.cfg_path, SDL_GetError());
        SDL_RemovePath(tmp_path);
    }
}

/* 首次启动无配置文件属正常（静默返回）；解析 key=value 行，跳过空行与 # 注释 */
static void plugin_cfg_load(void)
{
    const char* base_path = SDL_GetBasePath();
    if (base_path == NULL)
    {
        return;
    }
    SDL_snprintf(g_plugins.cfg_path, sizeof(g_plugins.cfg_path), "%splugins/plugins.cfg", base_path);

    SDL_IOStream* io = SDL_IOFromFile(g_plugins.cfg_path, "rb");
    if (io == NULL)
    {
        return;
    }
    Sint64 file_size = SDL_GetIOSize(io);
    if (file_size <= 0 || file_size > 64 * 1024)
    {
        SDL_CloseIO(io);
        return;
    }
    char* buffer = (char*)yia_malloc((size_t)file_size + 1);
    if (buffer == NULL)
    {
        SDL_CloseIO(io);
        return;
    }
    size_t read_bytes = SDL_ReadIO(io, buffer, (size_t)file_size);
    SDL_CloseIO(io);
    buffer[read_bytes] = '\0';

    char* line = buffer;
    while (line != NULL && *line != '\0')
    {
        char* next = SDL_strchr(line, '\n');
        if (next != NULL)
        {
            *next = '\0';
            next++;
        }
        int length = (int)SDL_strlen(line);
        while (length > 0 && (line[length - 1] == '\r' || line[length - 1] == ' ' || line[length - 1] == '\t'))
        {
            line[--length] = '\0';
        }
        if (length > 0 && line[0] != '#' && g_plugins.cfg_count < YIA_PLUGIN_CFG_MAX_ENTRIES)
        {
            const char* equals = SDL_strchr(line, '=');
            if (equals != NULL && equals != line)
            {
                int key_length = (int)(equals - line);
                int value_length = (int)SDL_strlen(equals + 1);
                char* key_copy = (char*)yia_malloc((size_t)key_length + 1);
                char* value_copy = (char*)yia_malloc((size_t)value_length + 1);
                if (key_copy != NULL && value_copy != NULL)
                {
                    SDL_memcpy(key_copy, line, (size_t)key_length);
                    key_copy[key_length] = '\0';
                    SDL_memcpy(value_copy, equals + 1, (size_t)value_length + 1);
                    if (g_plugins.cfg_count >= g_plugins.cfg_capacity)
                    {
                        int new_capacity = g_plugins.cfg_capacity == 0 ? 8 : g_plugins.cfg_capacity * 2;
                        struct plugin_cfg_entry_s* grown = (struct plugin_cfg_entry_s*)yia_realloc(
                            g_plugins.cfg_entries, (size_t)new_capacity * sizeof(struct plugin_cfg_entry_s));
                        if (grown == NULL)
                        {
                            yia_free(key_copy);
                            yia_free(value_copy);
                            continue;
                        }
                        g_plugins.cfg_entries = grown;
                        g_plugins.cfg_capacity = new_capacity;
                    }
                    if (g_plugins.cfg_count < g_plugins.cfg_capacity)
                    {
                        g_plugins.cfg_entries[g_plugins.cfg_count].key = key_copy;
                        g_plugins.cfg_entries[g_plugins.cfg_count].value = value_copy;
                        g_plugins.cfg_count++;
                    }
                    else
                    {
                        yia_free(key_copy);
                        yia_free(value_copy);
                    }
                }
                else
                {
                    yia_free(key_copy);
                    yia_free(value_copy);
                }
            }
        }
        line = next;
    }
    yia_free(buffer);
}

static void plugin_cfg_free(void)
{
    for (int i = 0; i < g_plugins.cfg_count; i++)
    {
        yia_free(g_plugins.cfg_entries[i].key);
        yia_free(g_plugins.cfg_entries[i].value);
    }
    yia_free(g_plugins.cfg_entries);
    g_plugins.cfg_entries = NULL;
    g_plugins.cfg_count = 0;
    g_plugins.cfg_capacity = 0;
    g_plugins.cfg_path[0] = '\0';
}

static const char* host_config_get(void* host, const char* key, const char* fallback)
{
    (void)host;
    if (key == NULL)
    {
        return fallback;
    }
    for (int i = 0; i < g_plugins.cfg_count; i++)
    {
        if (SDL_strcmp(g_plugins.cfg_entries[i].key, key) == 0)
        {
            return g_plugins.cfg_entries[i].value;
        }
    }
    return fallback;
}

/* ---- 音效控制（v3 追加；host = struct app_context_s*） ---- */

static int host_get_eq_band_count(void* host)
{
    (void)host;
    return YIA_EQ_BAND_COUNT;
}

static float host_get_eq_gain(void* host, int band)
{
    struct app_context_s* app = (struct app_context_s*)host;
    float gain[YIA_EQ_BAND_COUNT] = { 0.0f };
    float preamp = 0.0f;
    if (app->player != NULL)
    {
        audio_player_get_eq_gain(app->player, gain, &preamp);
    }
    if (band < 0 || band >= YIA_EQ_BAND_COUNT)
    {
        return 0.0f;
    }
    return gain[band];
}

static void host_set_eq_gain(void* host, int band, float db)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->player == NULL || app->eq == NULL)
    {
        return;
    }
    if (band < 0 || band >= YIA_EQ_BAND_COUNT)
    {
        LOG_WARN("plugin: 设置 EQ 增益段越界 %d（忽略）", band);

        return;
    }
    float gain[YIA_EQ_BAND_COUNT] = { 0.0f };
    float preamp = 0.0f;
    audio_player_get_eq_gain(app->player, gain, &preamp);
    gain[band] = SDL_clamp(db, -12.0f, 12.0f);
    audio_player_set_eq_gain(app->player, gain, preamp);
    LOG_INFO("plugin: 微调 EQ 段 %d = %.1f dB", band, gain[band]);
}

static void host_config_set(void* host, const char* key, const char* value)
{
    (void)host;
    if (key == NULL || key[0] == '\0')
    {
        return;
    }
    if (value == NULL)
    {
        value = "";
    }

    /* 已存在：原地替换后落盘 */
    for (int i = 0; i < g_plugins.cfg_count; i++)
    {
        if (SDL_strcmp(g_plugins.cfg_entries[i].key, key) == 0)
        {
            char* new_value = yia_strdup(value);
            if (new_value == NULL)
            {
                return;
            }
            yia_free(g_plugins.cfg_entries[i].value);
            g_plugins.cfg_entries[i].value = new_value;
            plugin_cfg_flush();
            return;
        }
    }

    /* 新增：超限保护 */
    if (g_plugins.cfg_count >= YIA_PLUGIN_CFG_MAX_ENTRIES)
    {
        LOG_WARN("plugin: 配置项已达上限 %d，忽略 %s", YIA_PLUGIN_CFG_MAX_ENTRIES, key);

        return;
    }
    if (g_plugins.cfg_count >= g_plugins.cfg_capacity)
    {
        int new_capacity = g_plugins.cfg_capacity == 0 ? 8 : g_plugins.cfg_capacity * 2;
        struct plugin_cfg_entry_s* grown = (struct plugin_cfg_entry_s*)yia_realloc(
            g_plugins.cfg_entries, (size_t)new_capacity * sizeof(struct plugin_cfg_entry_s));
        if (grown == NULL)
        {
            return;
        }
        g_plugins.cfg_entries = grown;
        g_plugins.cfg_capacity = new_capacity;
    }
    char* key_copy = yia_strdup(key);
    char* value_copy = yia_strdup(value);
    if (key_copy == NULL || value_copy == NULL)
    {
        yia_free(key_copy);
        yia_free(value_copy);
        return;
    }
    g_plugins.cfg_entries[g_plugins.cfg_count].key = key_copy;
    g_plugins.cfg_entries[g_plugins.cfg_count].value = value_copy;
    g_plugins.cfg_count++;
    plugin_cfg_flush();
}

static int host_config_delete(void* host, const char* key)
{
    (void)host;
    if (key == NULL || key[0] == '\0')
    {
        return 0;
    }
    for (int i = 0; i < g_plugins.cfg_count; i++)
    {
        if (SDL_strcmp(g_plugins.cfg_entries[i].key, key) != 0)
        {
            continue;
        }
        yia_free(g_plugins.cfg_entries[i].key);
        yia_free(g_plugins.cfg_entries[i].value);
        for (int j = i; j < g_plugins.cfg_count - 1; j++)
        {
            g_plugins.cfg_entries[j] = g_plugins.cfg_entries[j + 1];
        }
        g_plugins.cfg_count--;
        SDL_zero(g_plugins.cfg_entries[g_plugins.cfg_count]);
        plugin_cfg_flush();
        return 1;
    }
    return 0;
}

static int host_config_has(void* host, const char* key)
{
    (void)host;
    if (key == NULL)
    {
        return 0;
    }
    for (int i = 0; i < g_plugins.cfg_count; i++)
    {
        if (SDL_strcmp(g_plugins.cfg_entries[i].key, key) == 0)
        {
            return 1;
        }
    }
    return 0;
}

/* ---------- 宿主 API 实现（首参 host = struct app_context_s*） ---------- */

static void host_play(void* host)
{
    audio_player_play(((struct app_context_s*)host)->player);
}

static void host_pause(void* host)
{
    audio_player_pause(((struct app_context_s*)host)->player);
}

static void host_toggle_pause(void* host)
{
    app_toggle_pause((struct app_context_s*)host);
}

static void host_next_track(void* host)
{
    app_next_track((struct app_context_s*)host, 0);
}

static void host_prev_track(void* host)
{
    app_prev_track((struct app_context_s*)host);
}

static void host_seek(void* host, double seconds)
{
    app_seek_to((struct app_context_s*)host, seconds);
}

static double host_get_position(void* host)
{
    return ((struct app_context_s*)host)->cached_position;
}

static double host_get_duration(void* host)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->cached_duration >= 0.0)
    {
        return app->cached_duration;   /* 每帧读缓存，不碰解码锁（防冻结） */
    }
    return audio_player_get_duration(app->player);
}

static int host_get_state(void* host)
{
    return (int)audio_player_get_state(((struct app_context_s*)host)->player);
}

static float host_get_volume(void* host)
{
    return audio_player_get_volume(((struct app_context_s*)host)->player);
}

static void host_set_volume(void* host, float volume)
{
    struct app_context_s* app = (struct app_context_s*)host;
    app->volume = SDL_clamp(volume, 0.0f, 1.0f);
    audio_player_set_volume(app->player, app->volume);
}

static float host_get_speed(void* host)
{
    return audio_player_get_speed(((struct app_context_s*)host)->player);
}

static void host_set_speed(void* host, float speed)
{
    struct app_context_s* app = (struct app_context_s*)host;
    float clamped = SDL_clamp(speed, 0.5f, 2.0f);
    audio_player_set_speed(app->player, clamped);
    plugins_notify(app, YIA_EVENT_SPEED_CHANGED, &clamped);
}

static int host_get_loop_mode(void* host)
{
    return (int)((struct app_context_s*)host)->config.loop_mode;
}

static void host_set_loop_mode(void* host, int mode)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (mode >= APP_LOOP_OFF && mode < APP_LOOP_MODE_COUNT)
    {
        app->config.loop_mode = (enum app_loop_mode)mode;
    }
}

static int host_get_track_count(void* host)
{
    return ((struct app_context_s*)host)->playlist_count;
}

static int host_get_current_index(void* host)
{
    return ((struct app_context_s*)host)->current_index;
}

static const char* host_get_track_path(void* host, int index)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (index < 0 || index >= app->playlist_count)
    {
        return NULL;
    }
    return app->playlist[index];
}

static void host_load_track(void* host, int index, int autoplay)
{
    app_load_track((struct app_context_s*)host, index, autoplay);
}

static void host_add_paths(void* host, const char* const* paths, int count)
{
    app_add_paths((struct app_context_s*)host, paths, count, 0);
}

static int host_get_track_info(void* host, yia_track_info_t* out)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (out == NULL || app->current_index < 0)
    {
        return 0;
    }
    out->path = app->current_index < app->playlist_count ? app->playlist[app->current_index] : "";
    out->title = app->title;
    out->artist = app->artist;
    out->album = app->album;
    out->duration = audio_player_get_duration(app->player);
    out->index = app->current_index;
    out->count = app->playlist_count;
    return 1;
}

static int host_get_lyrics_line_count(void* host)
{
    return lyrics_line_count(((struct app_context_s*)host)->lyrics);
}

static double host_get_lyrics_line_time(void* host, int index)
{
    return lyrics_line_time(((struct app_context_s*)host)->lyrics, index);
}

static const char* host_get_lyrics_line_text(void* host, int index)
{
    return lyrics_line_text(((struct app_context_s*)host)->lyrics, index);
}

static int host_find_lyrics_line(void* host, double position)
{
    return lyrics_find_line(((struct app_context_s*)host)->lyrics, position);
}

static const float* host_get_spectrum_bars(void* host)
{
    return audio_fft_get_bars(((struct app_context_s*)host)->fft);
}

static int host_get_spectrum_bar_count(void* host)
{
    return audio_fft_get_bar_count(((struct app_context_s*)host)->fft);
}

static float host_get_spectrum_energy(void* host)
{
    return audio_fft_get_energy(((struct app_context_s*)host)->fft);
}

static int host_get_waveform(void* host, float* out, int max_count)
{
    return audio_fft_get_waveform(((struct app_context_s*)host)->fft, out, max_count);
}

/* 配置键名映射（yiamusic.ini 同名键） */
static int host_get_config_int(void* host, const char* key, int fallback)
{
    const struct app_config_s* config = &((struct app_context_s*)host)->config;
    if (key == NULL)
    {
        return fallback;
    }
    if (SDL_strcasecmp(key, "window_width") == 0) return config->window_width;
    if (SDL_strcasecmp(key, "window_height") == 0) return config->window_height;
    if (SDL_strcasecmp(key, "fft_size") == 0) return config->fft_size;
    if (SDL_strcasecmp(key, "spectrum_bars") == 0) return config->spectrum_bar_count;
    if (SDL_strcasecmp(key, "font_size_title") == 0) return config->font_size_title;
    if (SDL_strcasecmp(key, "font_size_info") == 0) return config->font_size_info;
    if (SDL_strcasecmp(key, "font_size_toast") == 0) return config->font_size_toast;
    if (SDL_strcasecmp(key, "font_size_list") == 0) return config->font_size_list;
    if (SDL_strcasecmp(key, "vsync") == 0) return config->vsync_enabled;
    return fallback;
}

static float host_get_config_float(void* host, const char* key, float fallback)
{
    const struct app_config_s* config = &((struct app_context_s*)host)->config;
    if (key == NULL)
    {
        return fallback;
    }
    if (SDL_strcasecmp(key, "spectrum_sensitivity") == 0) return config->spectrum_sensitivity;
    if (SDL_strcasecmp(key, "spectrum_attack") == 0) return config->spectrum_attack;
    if (SDL_strcasecmp(key, "spectrum_release") == 0) return config->spectrum_release;
    if (SDL_strcasecmp(key, "default_volume") == 0) return config->default_volume;
    return fallback;
}

static const char* host_get_config_string(void* host, const char* key, const char* fallback)
{
    const struct app_config_s* config = &((struct app_context_s*)host)->config;
    if (key == NULL)
    {
        return fallback;
    }
    if (SDL_strcasecmp(key, "font_path") == 0) return config->font_path;
    if (SDL_strcasecmp(key, "music_dir") == 0) return config->music_dir;
    return fallback;
}

static void host_draw_quad(void* host, float x, float y, float w, float h, const float rgba[4])
{
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_gpu_draw_quad(((struct app_context_s*)host)->renderer, x, y, w, h, color);
}

static void host_draw_rounded_rect(void* host, float x, float y, float w, float h,
                                   float radius, const float rgba[4])
{
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_gpu_draw_rounded_rect(((struct app_context_s*)host)->renderer, x, y, w, h, radius, color);
}

static void host_draw_circle(void* host, float x, float y, float radius, const float rgba[4])
{
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_gpu_draw_circle(((struct app_context_s*)host)->renderer, x, y, radius, color);
}

static void host_draw_text(void* host, float x, float y, const char* utf8,
                           float size_px, const float rgba[4])
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->text == NULL || utf8 == NULL)
    {
        return;
    }
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_text_draw(app->text, app->renderer, x, y, utf8, size_px, color);
}

static float host_measure_text(void* host, const char* utf8, float size_px)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->text == NULL || utf8 == NULL)
    {
        return 0.0f;
    }
    return render_text_measure(app->text, utf8, size_px);
}

static void host_get_window_size(void* host, int* out_w, int* out_h)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (out_w != NULL)
    {
        *out_w = render_gpu_get_width(app->renderer);
    }
    if (out_h != NULL)
    {
        *out_h = render_gpu_get_height(app->renderer);
    }
}

static void host_toast(void* host, const char* utf8)
{
    if (utf8 != NULL)
    {
        app_show_toast((struct app_context_s*)host, "%s", utf8);
    }
}

static void host_log(void* host, const char* utf8)
{
    (void)host;
    if (utf8 != NULL)
    {
        LOG_INFO("plugin: %s", utf8);

    }
}

static void host_log_ex(void* host, int level, const char* fmt, ...)
{
    (void)host;
    if (fmt == NULL)
    {
        return;
    }

    /* logger_write 是 varargs；va_list 不能直接透传（x64 上是指针，
       会被当成第一个 vararg 导致格式串错位）。先本地格式化再单串写入 */
    char buffer[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    logger_write((logger_level_t)level, "plugin", 0, "api", "%s", buffer);
}

static void* host_alloc(void* host, size_t size)
{
    (void)host;
    return yia_malloc(size);
}

static void host_free(void* host, void* ptr)
{
    (void)host;
    yia_free(ptr);
}

/* ---------- 内置 UI 组件（立即模式，仅 on_draw 内有效） ---------- */

/* 文字主题色（与 ui.c 一致的暖白/暖灰） */
static SDL_FColor widget_text_primary(void)
{
    const float* rgba = theme_get_color(YIA_COLOR_TEXT);
    SDL_FColor c = { rgba[0], rgba[1], rgba[2], 1.0f };
    return c;
}

static SDL_FColor widget_text_secondary(void)
{
    const float* rgba = theme_get_color(YIA_COLOR_DIM);
    SDL_FColor c = { rgba[0], rgba[1], rgba[2], 1.0f };
    return c;
}

/* 主题强调色（随主题变化：暖砂/青黛/暮紫/樱雾/纸白…） */
static SDL_FColor widget_accent(float k)
{
    const float* rgba = theme_get_color(YIA_COLOR_ACCENT);
    SDL_FColor c = { SDL_min(1.0f, rgba[0] * k),
                     SDL_min(1.0f, rgba[1] * k),
                     SDL_min(1.0f, rgba[2] * k), 1.0f };
    return c;
}

/* SDK 控件自适应：与 builtin_ui 相同基准（1280 宽，0.85..1.8）。
 * 控件位置/尺寸由插件传入，宿主只缩放内部细节（字号、圆角、内边距、热区），
 * 避免插件侧与宿主侧双重缩放。 */
static float host_ui_scale(struct app_context_s* app)
{
    float w = (float)render_gpu_get_width(app->renderer);
    float s = w / 1280.0f;
    if (s < 0.85f) s = 0.85f;
    if (s > 1.8f) s = 1.8f;
    return s;
}

static int widget_hover(const struct app_context_s* app, float x, float y, float w, float h)
{
    return app->mouse_inside && app->mouse_x >= x && app->mouse_x <= x + w &&
           app->mouse_y >= y && app->mouse_y <= y + h;
}

static void widget_draw_label(struct app_context_s* app, float x, float y,
                              float w, float h, const char* text, float size, SDL_FColor color)
{
    if (app->text == NULL || text == NULL)
    {
        return;
    }
    float tw = render_text_measure(app->text, text, size);
    render_text_draw(app->text, app->renderer, x + (w - tw) * 0.5f, y + (h - size) * 0.5f + 1.0f,
                     text, size, color);
}

/* 按钮防抖：同 id 250ms 内不重复触发（连点下一首 = 切歌风暴 → 同步 open 卡死） */
#define YIA_UI_BUTTON_DEBOUNCE_MS 250
#define YIA_UI_BUTTON_SLOTS 16
static uint64_t g_button_slot_id[YIA_UI_BUTTON_SLOTS];
static Uint64 g_button_slot_tick[YIA_UI_BUTTON_SLOTS];

static int button_debounce_allow(uint64_t id)
{
    Uint64 now = SDL_GetTicks();
    for (int i = 0; i < YIA_UI_BUTTON_SLOTS; i++)
    {
        if (g_button_slot_id[i] == id)
        {
            if (now - g_button_slot_tick[i] < YIA_UI_BUTTON_DEBOUNCE_MS)
            {
                return 0;   /* 距上次触发不足 250ms：忽略 */
            }
            g_button_slot_tick[i] = now;
            return 1;
        }
    }
    /* 空槽替换最旧槽 */
    int oldest = 0;
    for (int i = 1; i < YIA_UI_BUTTON_SLOTS; i++)
    {
        if (g_button_slot_tick[i] < g_button_slot_tick[oldest])
        {
            oldest = i;
        }
    }
    g_button_slot_id[oldest] = id;
    g_button_slot_tick[oldest] = now;
    return 1;
}

static int host_ui_button(void* host, uint64_t id, float x, float y,
                          float w, float h, const char* label)
{
    struct app_context_s* app = (struct app_context_s*)host;
    /* 参数为 1280×800 基准窗口坐标：按当前窗口整体等比缩放（位置与尺寸） */
    float s = host_ui_scale(app);
    x *= s;
    y *= s;
    w *= s;
    h *= s;
    int hover = widget_hover(app, x, y, w, h);
    if (hover)
    {
        app->mouse_over_plugin = 1;
    }

    if (app->mouse_pressed && hover)
    {
        app->plugin_active_id = id;
    }
    int clicked = 0;
    if (app->mouse_released && app->plugin_active_id == id)
    {
        clicked = hover && button_debounce_allow(id);
        app->plugin_active_id = 0;
    }

    SDL_FColor bg = widget_accent(1.0f);
    bg.a = hover ? 0.38f : 0.16f;
    render_gpu_draw_rounded_rect(app->renderer, x, y, w, h, 10.0f * s, bg);

    SDL_FColor border = widget_accent(1.0f);
    border.a = hover ? 0.7f : 0.25f;
    render_gpu_draw_rect_outline(app->renderer, x, y, w, h, 1.2f * s, border);

    widget_draw_label(app, x, y, w, h, label, (float)app->config.font_size_list * s,
                      widget_text_primary());
    return clicked;
}

static int host_ui_checkbox(void* host, uint64_t id, float x, float y,
                            const char* label, int* checked)
{
    (void)id;
    struct app_context_s* app = (struct app_context_s*)host;
    float s = host_ui_scale(app);
    x *= s;
    y *= s;
    float box_size = 18.0f * s;
    int hover = widget_hover(app, x, y, box_size, box_size);
    if (hover)
    {
        app->mouse_over_plugin = 1;
    }

    int value = checked != NULL ? *checked : 0;
    if (app->mouse_pressed && hover && checked != NULL)
    {
        value = !value;
        *checked = value;
    }

    SDL_FColor box = { 1, 1, 1, 0.10f };
    render_gpu_draw_rounded_rect(app->renderer, x, y, (float)box_size, (float)box_size, 5.0f * s, box);

    SDL_FColor border = widget_text_secondary();
    border.a = hover ? 0.8f : 0.4f;
    render_gpu_draw_rect_outline(app->renderer, x, y, (float)box_size, (float)box_size, 1.2f * s, border);

    if (value)
    {
        SDL_FColor mark = widget_accent(1.0f);
        render_gpu_draw_rounded_rect(app->renderer, x + 4.0f * s, y + 4.0f * s,
                                     (float)(box_size - 8.0f * s), (float)(box_size - 8.0f * s),
                                     3.0f * s, mark);
    }

    if (label != NULL)
    {
        render_text_draw(app->text, app->renderer, x + (float)box_size + 8.0f * s,
                         y + ((float)box_size - (float)app->config.font_size_list * s) * 0.5f + 1.0f,
                         label, (float)app->config.font_size_list * s, widget_text_primary());
    }
    return value;
}

static float host_ui_slider(void* host, uint64_t id, float x, float y, float width,
                            float value, float min_value, float max_value)
{
    struct app_context_s* app = (struct app_context_s*)host;

    float s = host_ui_scale(app);
    x *= s;
    y *= s;
    width *= s;
    float clamped = SDL_clamp(value, min_value, max_value);
    int hover = widget_hover(app, x - 8.0f * s, y - 10.0f * s, width + 16.0f * s, 26.0f * s);
    if (hover)
    {
        app->mouse_over_plugin = 1;
    }

    if (app->mouse_pressed && hover)
    {
        app->plugin_active_id = id;
    }
    if (app->plugin_active_id == id)
    {
        if (app->mouse_left && width > 1.0f)
        {
            float ratio = SDL_clamp((app->mouse_x - x) / width, 0.0f, 1.0f);
            clamped = min_value + ratio * (max_value - min_value);
        }
        if (app->mouse_released)
        {
            app->plugin_active_id = 0;
        }
    }

    float ratio = max_value > min_value ? (clamped - min_value) / (max_value - min_value) : 0.0f;

    SDL_FColor track = { 1, 1, 1, 0.15f };
    render_gpu_draw_rounded_rect(app->renderer, x, y + 6.0f * s, width, 4.0f * s, 2.0f * s, track);

    SDL_FColor fill = widget_accent(0.95f);
    if (ratio > 0.01f)
    {
        render_gpu_draw_rounded_rect(app->renderer, x, y + 6.0f * s, width * ratio, 4.0f * s,
                                     2.0f * s, fill);
    }
    SDL_FColor thumb = widget_text_primary();
    render_gpu_draw_circle(app->renderer, x + width * ratio, y + 8.0f * s, 6.0f * s, thumb);
    return clamped;
}

/* 前置声明：组件绘制 helpers 定义在本文件后部 */
static void api_draw_rounded_rect(struct app_context_s* app, float x, float y,
                                  float w, float h, float radius, const float rgba[4]);
static void api_draw_rounded_rect_outline(struct app_context_s* app, float x, float y,
                                          float w, float h, float radius, float thickness,
                                          const float rgba[4]);
static void api_draw_text(struct app_context_s* app, float x, float y, const char* text,
                          float size, const float rgba[4]);
static void theme_rgba(int slot, float alpha, float out[4]);

static int host_ui_slider_vertical(void* host, uint64_t id, float x, float y,
                                   float w, float h, float* value)
{
    struct app_context_s* app = (struct app_context_s*)host;
    float s = host_ui_scale(app);
    x *= s;
    y *= s;
    w *= s;
    h *= s;
    if (value == NULL || w <= 0.0f || h <= 0.0f)
    {
        return 0;
    }

    float v = SDL_clamp(*value, 0.0f, 1.0f);
    int hover = widget_hover(app, x, y, w, h);
    if (hover)
    {
        app->mouse_over_plugin = 1;
    }

    if (app->mouse_pressed && hover)
    {
        app->plugin_active_id = id;
    }

    int active = 0;
    if (app->plugin_active_id == id)
    {
        if (app->mouse_left && h > 1.0f)
        {
            v = SDL_clamp(1.0f - (app->mouse_y - y) / h, 0.0f, 1.0f);
            *value = v;
        }
        if (app->mouse_released)
        {
            app->plugin_active_id = 0;
        }
        active = 1;
    }

    float track_w = 4.0f * s;
    float track_x = x + (w - track_w) * 0.5f;
    SDL_FColor track = widget_text_secondary();
    track.a = 0.22f;
    render_gpu_draw_rounded_rect(app->renderer, track_x, y, track_w, h,
                                 track_w * 0.5f, track);

    float pad = 2.0f * s;
    float fill_h = (h - 2.0f * pad) * v;
    if (fill_h > 0.5f)
    {
        SDL_FColor fill = widget_accent(1.0f);
        fill.a = active ? 1.0f : 0.85f;
        render_gpu_draw_rounded_rect(app->renderer, track_x, y + h - pad - fill_h,
                                     track_w, fill_h, track_w * 0.5f, fill);
    }

    float thumb_y = y + h - pad - fill_h;
    render_gpu_draw_circle(app->renderer, x + w * 0.5f, thumb_y,
                           (active ? 6.5f : 5.5f) * s, widget_text_primary());
    return active || hover;
}

static int host_ui_tabs(void* host, uint64_t id, float x, float y, float w, float h,
                        const char* const* labels, int count, int* current)
{
    (void)id;
    struct app_context_s* app = (struct app_context_s*)host;
    float s = host_ui_scale(app);
    x *= s;
    y *= s;
    w *= s;
    h *= s;
    if (labels == NULL || count <= 0 || w <= 0.0f || h <= 0.0f)
    {
        return -1;
    }

    int selected = current != NULL ? *current : 0;
    selected = (int)SDL_clamp((float)selected, 0.0f, (float)(count - 1));

    float segment_w = w / (float)count;
    int hover_index = -1;
    for (int i = 0; i < count; i++)
    {
        if (widget_hover(app, x + segment_w * (float)i, y, segment_w, h))
        {
            hover_index = i;
            app->mouse_over_plugin = 1;
        }
    }

    int clicked = -1;
    if (app->mouse_pressed && hover_index >= 0)
    {
        clicked = hover_index;
        selected = hover_index;
        if (current != NULL)
        {
            *current = hover_index;
        }
    }

    SDL_FColor bg = widget_accent(1.0f);
    bg.a = 0.10f;
    render_gpu_draw_rounded_rect(app->renderer, x, y, w, h, h * 0.5f, bg);

    SDL_FColor border = widget_accent(1.0f);
    border.a = 0.22f;
    render_gpu_draw_rounded_rect_outline(app->renderer, x, y, w, h, h * 0.5f,
                                         1.2f * s, border);

    for (int i = 0; i < count; i++)
    {
        float segment_x = x + segment_w * (float)i;
        if (i == selected)
        {
            SDL_FColor pill = widget_accent(1.0f);
            pill.a = 0.20f;
            render_gpu_draw_rounded_rect(app->renderer,
                                         segment_x + 2.0f * s, y + 2.0f * s,
                                         segment_w - 4.0f * s, h - 4.0f * s,
                                         (h - 4.0f * s) * 0.5f, pill);
        }
        SDL_FColor color = (i == selected) ? widget_text_primary() : widget_text_secondary();
        widget_draw_label(app, segment_x, y, segment_w, h, labels[i],
                          (float)app->config.font_size_list * s * 0.95f, color);
    }
    return clicked;
}

static void host_ui_tooltip(void* host, float x, float y, const char* text)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (text == NULL || text[0] == '\0')
    {
        return;
    }
    float s = host_ui_scale(app);
    float size = 12.0f * s;
    float text_w = render_text_measure(app->text, text, size);
    float w = text_w + 18.0f * s;
    float h = 26.0f * s;
    x *= s;
    y *= s;

    float win_w = (float)render_gpu_get_width(app->renderer);
    float win_h = (float)render_gpu_get_height(app->renderer);
    if (x + w > win_w - 6.0f * s)
    {
        x = win_w - 6.0f * s - w;
    }
    if (y + h > win_h - 6.0f * s)
    {
        y = y - h - 12.0f * s;
    }
    x = SDL_max(x, 6.0f * s);
    y = SDL_max(y, 6.0f * s);

    float bg[4];
    float ring[4];
    float fg[4];
    theme_rgba(YIA_COLOR_SCRIM, 0.96f, bg);
    theme_rgba(YIA_COLOR_ACCENT, 0.30f, ring);
    theme_rgba(YIA_COLOR_TEXT, 0.95f, fg);
    api_draw_rounded_rect(app, x, y, w, h, 8.0f * s, bg);
    api_draw_rounded_rect_outline(app, x, y, w, h, 8.0f * s, 1.2f * s, ring);
    api_draw_text(app, x + 9.0f * s, y + (h - size) * 0.5f, text, size, fg);
}

static void host_ui_progress_bar(void* host, float x, float y, float width,
                                 float ratio, const float rgba[4])
{
    struct app_context_s* app = (struct app_context_s*)host;
    float s = host_ui_scale(app);
    x *= s;
    y *= s;
    width *= s;
    SDL_FColor track = { 1, 1, 1, 0.12f };
    render_gpu_draw_rounded_rect(app->renderer, x, y, width, 6.0f * s, 3.0f * s, track);

    float r = SDL_clamp(ratio, 0.0f, 1.0f);
    if (r > 0.01f)
    {
        SDL_FColor fill = { rgba[0], rgba[1], rgba[2], rgba[3] };
        render_gpu_draw_rounded_rect(app->renderer, x, y, width * r, 6.0f * s, 3.0f * s, fill);
    }
}

static void host_ui_badge(void* host, float x, float y, const char* text, const float rgba_text[4])
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (text == NULL || app->text == NULL)
    {
        return;
    }
    float s = host_ui_scale(app);
    x *= s;
    y *= s;
    float size = (float)app->config.font_size_list * s;
    float tw = render_text_measure(app->text, text, size);

    if (widget_hover(app, x, y, tw + 28.0f * s, size + 18.0f * s))
    {
        app->mouse_over_plugin = 1;
    }

    SDL_FColor bg = { 0.05f, 0.045f, 0.04f, 0.75f };
    render_gpu_draw_rounded_rect(app->renderer, x, y, tw + 28.0f * s, size + 18.0f * s,
                                 (size + 18.0f * s) * 0.5f, bg);
    SDL_FColor color = { rgba_text[0], rgba_text[1], rgba_text[2], rgba_text[3] };
    render_text_draw(app->text, app->renderer, x + 14.0f * s, y + 9.0f * s, text, size, color);
}

static int host_has_album_art(void* host)
{
    return ((struct app_context_s*)host)->album_texture != NULL;
}

static void host_draw_album_art(void* host, float x, float y, float w, float h, float alpha)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->album_texture == NULL)
    {
        return;
    }
    render_gpu_queue_texture(app->renderer, (SDL_GPUTexture*)app->album_texture,
                             x, y, w, h, SDL_clamp(alpha, 0.0f, 1.0f));
}

static int host_is_favorite(void* host, int index)
{
    return app_is_favorite((struct app_context_s*)host, index);
}

static void host_toggle_favorite(void* host, int index)
{
    app_toggle_favorite_index((struct app_context_s*)host, index);
}

static double host_get_lyrics_offset(void* host)
{
    return ((struct app_context_s*)host)->lyrics_offset;
}

static void host_set_lyrics_offset(void* host, double offset)
{
    struct app_context_s* app = (struct app_context_s*)host;
    app->lyrics_offset = SDL_clamp(offset, -10.0, 10.0);
}

/* ---------- 引擎输入快照 / 状态查询（v1 追加） ---------- */

static void host_get_mouse_state(void* host, float* out_x, float* out_y, int* out_inside)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (out_x != NULL) *out_x = app->mouse_x;
    if (out_y != NULL) *out_y = app->mouse_y;
    if (out_inside != NULL) *out_inside = app->mouse_inside;
}

static int host_get_mouse_left(void* host)
{
    return ((struct app_context_s*)host)->mouse_left;
}

static int host_get_mouse_pressed(void* host)
{
    return ((struct app_context_s*)host)->mouse_pressed;
}

static int host_get_mouse_released(void* host)
{
    return ((struct app_context_s*)host)->mouse_released;
}

static int host_get_mouse_right(void* host)
{
    return ((struct app_context_s*)host)->mouse_right;
}

static int host_get_mouse_right_pressed(void* host)
{
    return ((struct app_context_s*)host)->mouse_right_pressed;
}

static float host_get_mouse_wheel(void* host)
{
    struct app_context_s* app = (struct app_context_s*)host;
    float value = app->mouse_wheel_accum;
    app->mouse_wheel_accum = 0.0f;
    return value;
}

/* ---- v8：插件纹理上传 ---- */

static void* host_create_texture(void* host, int width, int height, const unsigned char* rgba)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->renderer == NULL || rgba == NULL || width <= 0 || height <= 0)
    {
        return NULL;
    }
    SDL_GPUTexture* tex = render_gpu_create_color_texture(app->renderer, width, height, rgba);
    if (tex == NULL)
    {
        return NULL;
    }
    struct live_texture_s* node = (struct live_texture_s*)yia_malloc(sizeof(struct live_texture_s));
    if (node == NULL)
    {
        render_gpu_destroy_texture(app->renderer, tex);
        return NULL;
    }
    node->tex = tex;
    node->next = app->live_textures;
    app->live_textures = node;
    return tex;
}

static void host_destroy_texture(void* host, void* texture)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->renderer == NULL || texture == NULL)
    {
        return;
    }
    struct live_texture_s** pp = &app->live_textures;
    while (*pp != NULL)
    {
        if ((*pp)->tex == (SDL_GPUTexture*)texture)
        {
            struct live_texture_s* doomed = *pp;
            *pp = doomed->next;
            yia_free(doomed);
            break;
        }
        pp = &(*pp)->next;
    }
    render_gpu_destroy_texture(app->renderer, (SDL_GPUTexture*)texture);
}

static void host_draw_texture(void* host, void* texture, float x, float y, float w, float h,
                              float alpha)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->renderer == NULL || texture == NULL)
    {
        return;
    }
    render_gpu_queue_plugin_texture(app->renderer, (SDL_GPUTexture*)texture, x, y, w, h, alpha);
}

/* ---- v9：插件 Shader ---- */

static int host_create_plugin_shader(void* host, const char* fragment_hlsl)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->renderer == NULL || fragment_hlsl == NULL)
    {
        return -1;
    }
    return render_gpu_create_plugin_shader(app->renderer, fragment_hlsl);
}

static void host_destroy_plugin_shader(void* host, int pipeline_id)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->renderer == NULL || pipeline_id < 0)
    {
        return;
    }
    render_gpu_destroy_plugin_shader(app->renderer, pipeline_id);
}

static const float* host_get_theme_color(void* host, int slot)
{
    (void)host;
    return theme_get_color(slot);
}

static const char* host_get_ui_text(void* host, const char* key)
{
    (void)host;
    return theme_get_text(key);
}

static void host_open_url(void* host, const char* url)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL || url == NULL || url[0] == '\0')
    {
        return;
    }
    app_add_paths(app, (const char* const*)&url, 1, 1);
}

static void host_draw_plugin_shader(void* host, int pipeline_id, float x, float y, float w, float h)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->renderer == NULL || pipeline_id < 0)
    {
        return;
    }
    render_gpu_draw_plugin_shader(app->renderer, pipeline_id, x, y, w, h);
}

static void host_mark_plugin_ui_hover(void* host)
{
    ((struct app_context_s*)host)->mouse_over_plugin = 1;
}

static void host_set_progress_dragging(void* host, int dragging)
{
    ((struct app_context_s*)host)->progress_dragging = dragging ? 1 : 0;
}

static int host_get_ab_active(void* host)
{
    return ((struct app_context_s*)host)->ab_active;
}

static double host_get_ab_start(void* host)
{
    return ((struct app_context_s*)host)->ab_start;
}

static double host_get_ab_end(void* host)
{
    return ((struct app_context_s*)host)->ab_end;
}

static int host_get_sleep_minutes(void* host)
{
    return ((struct app_context_s*)host)->sleep_minutes;
}

static double host_get_sleep_deadline(void* host)
{
    return ((struct app_context_s*)host)->sleep_deadline;
}

static int host_get_toast(void* host, char* out_text, int out_size, float* out_age_ratio)
{
    struct app_context_s* app = (struct app_context_s*)host;
    double now = utils_monotonic_seconds();

    if (app->toast_expire <= 0.0 || now >= app->toast_expire)
    {
        return 0;
    }
    if (out_text != NULL && out_size > 0)
    {
        SDL_strlcpy(out_text, app->toast_text, (size_t)out_size);
    }
    if (out_age_ratio != NULL && app->toast_total > 0.0)
    {
        *out_age_ratio = SDL_clamp((float)((app->toast_expire - now) / app->toast_total), 0.0f, 1.0f);
    }
    return 1;
}

static int host_get_visual_style(void* host)
{
    return (int)((struct app_context_s*)host)->config.visual_style;
}

static void host_set_visual_style(void* host, int style)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (style >= APP_VISUAL_BARS && style < APP_VISUAL_STYLE_COUNT)
    {
        app->config.visual_style = (enum app_visual_style)style;
    }
}

static double host_get_last_activity(void* host)
{
    return ((struct app_context_s*)host)->last_activity;
}

static const char* host_format_time(void* host, double seconds)
{
    (void)host;
    return utils_format_time_buffer(seconds);
}

static void host_draw_triangle(void* host, float x1, float y1, float x2, float y2,
                               float x3, float y3, const float rgba[4])
{
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_gpu_draw_filled_triangle(((struct app_context_s*)host)->renderer,
                                    x1, y1, x2, y2, x3, y3, color);
}

static void host_draw_colored_triangle(void* host, float x1, float y1, const float rgba1[4],
                                       float x2, float y2, const float rgba2[4],
                                       float x3, float y3, const float rgba3[4])
{
    SDL_FColor c1 = { rgba1[0], rgba1[1], rgba1[2], rgba1[3] };
    SDL_FColor c2 = { rgba2[0], rgba2[1], rgba2[2], rgba2[3] };
    SDL_FColor c3 = { rgba3[0], rgba3[1], rgba3[2], rgba3[3] };
    render_gpu_draw_colored_triangle(((struct app_context_s*)host)->renderer,
                                     x1, y1, c1, x2, y2, c2, x3, y3, c3);
}

static void host_draw_gradient_quad(void* host, float x, float y, float w, float h,
                                    const float rgba_top[4], const float rgba_bottom[4])
{
    SDL_FColor top = { rgba_top[0], rgba_top[1], rgba_top[2], rgba_top[3] };
    SDL_FColor bottom = { rgba_bottom[0], rgba_bottom[1], rgba_bottom[2], rgba_bottom[3] };
    render_gpu_draw_gradient_quad(((struct app_context_s*)host)->renderer, x, y, w, h, top, bottom);
}

static void host_draw_ring_arc(void* host, float center_x, float center_y,
                               float radius_inner, float radius_outer,
                               float start_angle_deg, float end_angle_deg, const float rgba[4])
{
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_gpu_draw_ring_arc(((struct app_context_s*)host)->renderer,
                             center_x, center_y, radius_inner, radius_outer,
                             start_angle_deg, end_angle_deg, color);
}

static void host_draw_rect_outline(void* host, float x, float y, float w, float h,
                                   float thickness, const float rgba[4])
{
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_gpu_draw_rect_outline(((struct app_context_s*)host)->renderer, x, y, w, h, thickness, color);
}

static void host_draw_line(void* host, float x1, float y1, float x2, float y2,
                           float thickness, const float rgba[4])
{
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_gpu_draw_line(((struct app_context_s*)host)->renderer, x1, y1, x2, y2, thickness, color);
}

static void host_draw_rounded_rect_outline(void* host, float x, float y, float w, float h,
                                           float radius, float thickness, const float rgba[4])
{
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_gpu_draw_rounded_rect_outline(((struct app_context_s*)host)->renderer,
                                         x, y, w, h, radius, thickness, color);
}

static void host_draw_text_shadow(void* host, float x, float y, const char* utf8,
                                  float size_px, const float rgba[4], float offset_px)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->text == NULL || utf8 == NULL)
    {
        return;
    }
    SDL_FColor shadow = { 0.0f, 0.0f, 0.0f, rgba[3] * 0.55f };
    render_text_draw(app->text, app->renderer, x + offset_px, y + offset_px, utf8, size_px, shadow);
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_text_draw(app->text, app->renderer, x, y, utf8, size_px, color);
}

static void host_draw_text_ellipsized(void* host, float x, float y, const char* utf8,
                                      float size_px, const float rgba[4], float max_width)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->text == NULL || utf8 == NULL)
    {
        return;
    }
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_text_draw_ellipsized(app->text, app->renderer, x, y, utf8, size_px, color, max_width);
}

static void host_draw_text_ellipsized_dynamic(void* host, float x, float y, const char* utf8,
                                              float size_px, const float rgba[4], float max_width)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->text == NULL || utf8 == NULL)
    {
        return;
    }
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_text_draw_ellipsized_dynamic(app->text, app->renderer, x, y, utf8, size_px, color, max_width);
}

static void* host_line_layout_create(void* host, const char* utf8, float size_px,
                                     int dynamic, float max_width)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->text == NULL || utf8 == NULL)
    {
        return NULL;
    }
    if (max_width > 0.0f)
    {
        return render_text_line_layout_create_ellipsized(app->text, app->renderer,
                                                         utf8, size_px, dynamic, max_width);
    }
    return render_text_line_layout_create(app->text, app->renderer, utf8, size_px, dynamic);
}

static void host_line_layout_destroy(void* host, void* layout)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->text == NULL || layout == NULL)
    {
        return;
    }
    render_text_line_layout_destroy((struct text_line_layout_s*)layout);
}

static void host_line_layout_draw(void* host, void* layout, float x, float y,
                                  float scale, const float rgba[4])
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->renderer == NULL || layout == NULL)
    {
        return;
    }
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_text_line_layout_draw(app->renderer, (const struct text_line_layout_s*)layout,
                                 x, y, scale, color);
}

/* ---- SDK v5：文本对齐 / 动态文本 / 布局宽度 / 列表管理 / 环境 ---- */

static void host_draw_text_aligned(void* host, float x, float y, float w, float h,
                                   int align_h, int align_v, const char* utf8,
                                   float size_px, const float rgba[4])
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->text == NULL || utf8 == NULL)
    {
        return;
    }
    float tw = render_text_measure(app->text, utf8, size_px);
    float tx = x;
    if (align_h == 1)
    {
        tx = x + (w - tw) * 0.5f;
    }
    else if (align_h == 2)
    {
        tx = x + w - tw;
    }
    float ty = y;
    if (align_v == 1)
    {
        ty = y + (h - size_px) * 0.5f;
    }
    else if (align_v == 2)
    {
        ty = y + h - size_px;
    }
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_text_draw(app->text, app->renderer, tx, ty, utf8, size_px, color);
}

static void host_draw_text_dynamic(void* host, float x, float y, const char* utf8,
                                   float size_px, const float rgba[4])
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->text == NULL || utf8 == NULL)
    {
        return;
    }
    SDL_FColor color = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_text_draw_dynamic(app->text, app->renderer, x, y, utf8, size_px, color);
}

static float host_line_layout_width(void* host, void* layout)
{
    (void)host;
    if (layout == NULL)
    {
        return 0.0f;
    }
    return render_text_line_layout_width((const struct text_line_layout_s*)layout);
}

static void host_remove_track(void* host, int index)
{
    app_remove_track((struct app_context_s*)host, index);
}

static int host_is_fullscreen(void* host)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->window == NULL)
    {
        return 0;
    }
    return (SDL_GetWindowFlags(app->window) & SDL_WINDOW_FULLSCREEN) != 0;
}

static const char* host_get_runtime_dir(void* host)
{
    (void)host;
    return SDL_GetBasePath();
}

/* 插件名 → 目录名（仅保留字母数字/_/-，其余替换为 _） */
static void plugin_dir_name(const char* name, char* out, size_t cap)
{
    size_t n = 0;
    for (const char* p = name; *p != '\0' && n + 1 < cap; p++)
    {
        char c = *p;
        int keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '_' || c == '-';
        out[n++] = keep ? c : '_';
    }
    if (n == 0)
    {
        SDL_strlcpy(out, "plugin", cap);
        return;
    }
    out[n] = '\0';
}

static int host_get_plugin_data_dir(void* host, const char* plugin_name,
                                    char* out, int out_size)
{
    (void)host;
    if (plugin_name == NULL || out == NULL || out_size <= 1)
    {
        return 0;
    }

    char safe[64];
    plugin_dir_name(plugin_name, safe, sizeof(safe));

    const char* base = SDL_GetBasePath();
    if (base == NULL)
    {
        return 0;
    }

    char dir[1024];
    SDL_snprintf(dir, sizeof(dir), "%splugins", base);
    if (!utils_is_directory(dir))
    {
        SDL_CreateDirectory(dir);
    }
    SDL_snprintf(dir, sizeof(dir), "%splugins/data", base);
    if (!utils_is_directory(dir))
    {
        SDL_CreateDirectory(dir);
    }
    SDL_snprintf(dir, sizeof(dir), "%splugins/data/%s", base, safe);
    if (!utils_is_directory(dir))
    {
        SDL_CreateDirectory(dir);
    }
    if (!utils_is_directory(dir))
    {
        return 0;
    }

    SDL_snprintf(out, (size_t)out_size, "%s/", dir);
    return 1;
}

/* ---------- 第一梯队宿主实现 ---------- */


/* ---------- 第一梯队辅助 ---------- */

static int point_in_ext(const struct app_context_s* app, float x, float y, float w, float h)
{
    return app->mouse_inside && app->mouse_x >= x && app->mouse_x <= x + w &&
           app->mouse_y >= y && app->mouse_y <= y + h;
}

static int mouse_pressed_ext(const struct app_context_s* app)
{
    /* 帧内边沿：主循环每帧计算 mouse_pressed 后才回调插件，
       不能再从 mouse_left/prev 现算——prev 在回调前已更新，结果恒为 false */
    return app->mouse_pressed;
}

static int mouse_released_ext(const struct app_context_s* app)
{
    return app->mouse_released;
}

static double app_now_seconds(const struct app_context_s* app)
{
    return app->cached_position;
}

static void api_draw_rounded_rect(struct app_context_s* app, float x, float y,
                                  float w, float h, float r, const float rgba[4])
{
    SDL_FColor c = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_gpu_draw_rounded_rect(app->renderer, x, y, w, h, r, c);
}

static void api_draw_rect_outline(struct app_context_s* app, float x, float y,
                                  float w, float h, float t, const float rgba[4])
{
    SDL_FColor c = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_gpu_draw_rect_outline(app->renderer, x, y, w, h, t, c);
}

static void api_draw_rounded_rect_outline(struct app_context_s* app, float x, float y,
                                          float w, float h, float radius, float thickness,
                                          const float rgba[4])
{
    SDL_FColor c = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_gpu_draw_rounded_rect_outline(app->renderer, x, y, w, h, radius, thickness, c);
}

static void api_draw_text(struct app_context_s* app, float x, float y,
                          const char* text, float size, const float rgba[4])
{
    if (app->text == NULL || text == NULL)
    {
        return;
    }
    SDL_FColor c = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_text_draw(app->text, app->renderer, x, y, text, size, c);
}

static void api_draw_quad(struct app_context_s* app, float x, float y,
                          float w, float h, const float rgba[4])
{
    SDL_FColor c = { rgba[0], rgba[1], rgba[2], rgba[3] };
    render_gpu_draw_quad(app->renderer, x, y, w, h, c);
}

static void host_draw_album_art_ex(void* host, float x, float y, float w, float h, int mode)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app->album_texture == NULL)
    {
        return;
    }

    /* mode: 0=拉伸填充 1=保持比例居中裁剪 2=圆角遮罩（8% 圆角，SDF 抗锯齿） */
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 1.0f;
    float v1 = 1.0f;
    float tex_w = (float)app->album_texture_w;
    float tex_h = (float)app->album_texture_h;

    if (mode == 1 && tex_w > 0.0f && tex_h > 0.0f && w > 0.0f && h > 0.0f)
    {
        float tex_aspect = tex_w / tex_h;
        float box_aspect = w / h;
        if (tex_aspect > box_aspect)
        {
            float used = box_aspect / tex_aspect;   /* 左右裁掉 */
            u0 = (1.0f - used) * 0.5f;
            u1 = 1.0f - u0;
        }
        else
        {
            float used = tex_aspect / box_aspect;   /* 上下裁掉 */
            v0 = (1.0f - used) * 0.5f;
            v1 = 1.0f - v0;
        }
    }

    float corner = 0.0f;
    if (mode == 2)
    {
        corner = SDL_min(w, h) * 0.08f;
    }

    render_gpu_queue_texture_uv(app->renderer, (SDL_GPUTexture*)app->album_texture,
                                x, y, w, h, u0, v0, u1, v1, corner, 1.0f);
}

static void host_queue_move(void* host, int from, int to)
{
    app_queue_move((struct app_context_s*)host, from, to);
}

static void host_queue_remove(void* host, int index)
{
    app_queue_remove((struct app_context_s*)host, index);
}

static void host_queue_shuffle(void* host)
{
    app_queue_shuffle((struct app_context_s*)host);
}

static void host_register_dsp(void* host, yia_dsp_fn fn, void* userdata)
{
    struct app_context_s* app = (struct app_context_s*)host;
    audio_player_set_dsp(app->player, fn, userdata);
}

static void theme_rgba(int slot, float alpha, float out[4])
{
    const float* c = theme_get_color(slot);
    out[0] = c[0];
    out[1] = c[1];
    out[2] = c[2];
    out[3] = c[3] * alpha;
}

static int host_ui_menu(void* host, uint64_t id, float x, float y,
                        const char* const* items, int count)
{
    (void)id;
    struct app_context_s* app = (struct app_context_s*)host;
    if (items == NULL || count <= 0)
    {
        return -1;
    }

    int result = -1;
    /* 参数为 1280×800 基准坐标（与 ui_button 等一致），按窗口等比缩放 */
    float s = host_ui_scale(app);
    x *= s;
    y *= s;

    float w = 200.0f * s;
    float item_h = 32.0f * s;
    float h = (float)count * item_h + 8.0f * s;
    float margin = 6.0f * s;
    int win_w = render_gpu_get_width(app->renderer);
    int win_h = render_gpu_get_height(app->renderer);
    if (x + w > (float)win_w - margin)
    {
        x = (float)win_w - w - margin;
    }
    if (y + h > (float)win_h - margin)
    {
        y = (float)win_h - h - margin;
    }
    if (x < margin)
    {
        x = margin;
    }
    if (y < margin)
    {
        y = margin;
    }

    /* 悬停即屏蔽窗口拖拽 */
    if (point_in_ext(app, x, y, w, h))
    {
        app->mouse_over_plugin = 1;
    }

    /* 展开/关闭：由调用方用 mouse_right_pressed 控制；这里只处理选中 */
    if (mouse_released_ext(app))
    {
        for (int i = 0; i < count; i++)
        {
            float item_y = y + 4.0f * s + (float)i * item_h;
            if (point_in_ext(app, x, item_y, w, item_h))
            {
                result = i;
                break;
            }
        }
    }

    /* 主题化：强调色圆角描边环 + 内层压暗底 */
    float ring[4];
    float bg[4];
    float hover[4];
    float text[4];
    theme_rgba(YIA_COLOR_ACCENT, 0.35f, ring);
    theme_rgba(YIA_COLOR_SCRIM, 0.96f, bg);
    theme_rgba(YIA_COLOR_ACCENT, 0.14f, hover);
    theme_rgba(YIA_COLOR_TEXT, 0.92f, text);

    api_draw_rounded_rect(app, x, y, w, h, 10.0f * s, ring);
    api_draw_rounded_rect(app, x + 1.2f * s, y + 1.2f * s,
                          w - 2.4f * s, h - 2.4f * s, 9.0f * s, bg);

    for (int i = 0; i < count; i++)
    {
        float item_y = y + 4.0f * s + (float)i * item_h;
        if (point_in_ext(app, x, item_y, w, item_h))
        {
            api_draw_rounded_rect(app, x + 5.0f * s, item_y,
                                  w - 10.0f * s, item_h, 6.0f * s, hover);
        }
        api_draw_text(app, x + 16.0f * s, item_y + 8.0f * s, items[i], 15.0f * s, text);
    }
    return result;
}

static int host_ui_text_input(void* host, uint64_t id, float x, float y,
                              float w, float h, char* buf, int buf_size, int focused)
{
    (void)buf_size;
    (void)focused;   /* 聚焦可见性改由宿主激活态决定（text_input_active && id 匹配） */
    struct app_context_s* app = (struct app_context_s*)host;
    int hover = point_in_ext(app, x, y, w, h);
    if (hover)
    {
        app->mouse_over_plugin = 1;
    }

    /* 点击切换聚焦 */
    if (mouse_pressed_ext(app) && hover)
    {
        app->text_input_active = 1;
        app->text_input_focused_id = (long long)id;
        app->text_input_buf_ptr = buf;
        app->text_input_buf_cap = buf_size;
        if (app->window != NULL)
        {
            SDL_StartTextInput(app->window);
        }
    }
    else if (mouse_pressed_ext(app) && !hover && app->text_input_focused_id == (long long)id)
    {
        app->text_input_active = 0;
        app->text_input_focused_id = -1;
        app->text_input_buf_ptr = NULL;
        app->text_input_buf_cap = 0;
        if (app->window != NULL)
        {
            SDL_StopTextInput(app->window);
        }
    }

    /* 聚焦可见性：宿主已激活该框（text_input_active 且 id 匹配）即视为聚焦，
       即使调用方本帧传 focused=0 也保持显示光标/边框——否则输入框吞掉全部按键
       却没有任何视觉反馈（用户按什么键都没反应）。 */
    int is_focused = app->text_input_active &&
                     app->text_input_focused_id == (long long)id;

    /* 绘制背景 */
    float bg[4] = { 1.0f, 1.0f, 1.0f, 0.08f };
    if (is_focused)
    {
        bg[3] = 0.14f;
    }
    api_draw_rounded_rect(app, x, y, w, h, 6.0f, bg);
    float border[4] = { 0.92f, 0.68f, 0.38f, is_focused ? 0.7f : 0.25f };
    api_draw_rect_outline(app, x, y, w, h, 1.2f, border);

    /* 文本 */
    if (buf != NULL && buf[0] != '\0')
    {
        float text_rgba[4] = { 0.95f, 0.93f, 0.88f, 0.9f };
        api_draw_text(app, x + 8.0f, y + (h - (float)app->config.font_size_list) * 0.5f,
                      buf, (float)app->config.font_size_list, text_rgba);
    }

    /* 光标（聚焦时闪烁） */
    if (is_focused)
    {
        float text_w = (buf != NULL && buf[0] != 0)
                           ? render_text_measure(app->text, buf, (float)app->config.font_size_list)
                           : 0.0f;
        if (fmodf((float)app_now_seconds(app), 1.0f) < 0.5f)
        {
            float cursor[4] = { 0.95f, 0.93f, 0.88f, 0.6f };
            api_draw_quad(app, x + 8.0f + text_w, y + 6.0f, 1.5f, h - 12.0f, cursor);
        }
    }
    return is_focused;
}

/* 文本输入（v12）：程序化聚焦，不依赖点击 */
static int host_begin_text_input(void* host, char* buf, int cap)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL || buf == NULL || cap <= 1 || app->window == NULL)
    {
        return 0;
    }
    app->text_input_active = 1;
    app->text_input_focused_id = -1;
    app->text_input_buf_ptr = buf;
    app->text_input_buf_cap = cap;
    SDL_StartTextInput(app->window);
    return 1;
}

static void host_end_text_input(void* host)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL)
    {
        return;
    }
    app->text_input_active = 0;
    app->text_input_focused_id = -1;
    app->text_input_buf_ptr = NULL;
    app->text_input_buf_cap = 0;
    if (app->window != NULL)
    {
        SDL_StopTextInput(app->window);
    }
}

static int host_is_text_input_active(void* host)
{
    struct app_context_s* app = (struct app_context_s*)host;
    return (app != NULL) ? app->text_input_active : 0;
}

/* SDK v13：插件请求退出（自绘关闭按钮） */
static void host_request_quit(void* host)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app != NULL)
    {
        LOG_INFO("host: 插件请求退出");
        app->quit = 1;
    }
}

/* SDK v17：UI 图层 */
static void host_set_layer(void* host, float z)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app != NULL && app->renderer != NULL)
    {
        render_gpu_set_layer(app->renderer, z);
    }
}

/* SDK v17：UI 节点透明度/位移 */
static void host_set_ui_alpha(void* host, float alpha)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app != NULL && app->renderer != NULL) render_gpu_set_ui_alpha(app->renderer, alpha);
}

static void host_set_ui_offset(void* host, float dx, float dy)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app != NULL && app->renderer != NULL) render_gpu_set_ui_offset(app->renderer, dx, dy);
}

/* SDK v17：UI 节点缩放 */
static void host_set_ui_scale(void* host, float scale)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app != NULL && app->renderer != NULL) render_gpu_set_ui_scale(app->renderer, scale);
}

/* SDK v14：星空参数实时调整 */
static void host_set_starfield(void* host, float density, float twinkle,
                               float speed, float brightness, float meteor, float nebula)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL)
    {
        return;
    }
    app->config.stars_density = SDL_clamp(density, 0.0f, 1.0f);
    app->config.stars_twinkle = SDL_clamp(twinkle, 0.0f, 1.0f);
    app->config.stars_speed = SDL_clamp(speed, 0.0f, 3.0f);
    app->config.stars_brightness = SDL_clamp(brightness, 0.0f, 2.0f);
    app->config.stars_meteor = SDL_clamp(meteor, 0.0f, 1.0f);
    app->config.stars_nebula = SDL_clamp(nebula, 0.0f, 1.0f);
    app->config.stars_enabled = 1;
    int light = theme_current_is_light();
    render_gpu_set_starfield(app->renderer,
                             light ? 0.0f : app->config.stars_density,
                             light ? 0.0f : app->config.stars_twinkle,
                             light ? 0.0f : app->config.stars_speed,
                             light ? 0.0f : app->config.stars_brightness,
                             light ? 0.0f : app->config.stars_meteor,
                             light ? 0.0f : app->config.stars_nebula);
}

/* SDK v15：桌面歌词样式实时调整 */
static void host_set_desktop_lyrics_style(void* host, float font_size, float opacity)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL)
    {
        return;
    }
    app->config.desktop_lyrics_size = SDL_clamp(font_size, 20.0f, 48.0f);
    app->config.desktop_lyrics_opacity = SDL_clamp(opacity, 0.2f, 1.0f);
    if (app->desktop_lyrics != NULL)
    {
        desktop_lyrics_set_style(app->desktop_lyrics,
                                 app->config.desktop_lyrics_size,
                                 app->config.desktop_lyrics_opacity);
    }
}

static int host_get_desktop_lyrics_style(void* host, float* out_font_size, float* out_opacity)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL)
    {
        return 0;
    }
    if (out_font_size != NULL)
    {
        *out_font_size = app->config.desktop_lyrics_size;
    }
    if (out_opacity != NULL)
    {
        *out_opacity = app->config.desktop_lyrics_opacity;
    }
    return 1;
}

static const float* host_get_theme_color_at(void* host, int theme_index, int slot)
{
    (void)host;
    return theme_get_color_at(theme_index, slot);
}

static int host_get_starfield(void* host, float out_values[6])
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL || out_values == NULL)
    {
        return 0;
    }
    out_values[0] = app->config.stars_density;
    out_values[1] = app->config.stars_twinkle;
    out_values[2] = app->config.stars_speed;
    out_values[3] = app->config.stars_brightness;
    out_values[4] = app->config.stars_meteor;
    out_values[5] = app->config.stars_nebula;
    return 1;
}

/* ---------- SDK v7 宿主实现 ---------- */

static int host_register_visual_style(void* host, const char* name)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL || name == NULL || name[0] == '\0')
    {
        return -1;
    }
    if (app->plugin_style_count >= (int)(sizeof(app->plugin_styles) / sizeof(app->plugin_styles[0])))
    {
        return -1;
    }
    /* 重名返回已有 id */
    for (int i = 0; i < app->plugin_style_count; i++)
    {
        if (SDL_strcmp(app->plugin_styles[i].name, name) == 0)
        {
            return APP_VISUAL_STYLE_COUNT + i;
        }
    }
    SDL_strlcpy(app->plugin_styles[app->plugin_style_count].name, name,
                sizeof(app->plugin_styles[app->plugin_style_count].name));
    int id = APP_VISUAL_STYLE_COUNT + app->plugin_style_count;
    app->plugin_style_count++;
    LOG_INFO("plugin: 注册视觉风格 id=%d name=%s", id, name);
    return id;
}

static int host_get_visual_style_count(void* host)
{
    struct app_context_s* app = (struct app_context_s*)host;
    return (app != NULL) ? app->plugin_style_count : 0;
}

static const char* host_get_visual_style_name(void* host, int index)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL || index < 0 || index >= app->plugin_style_count)
    {
        return NULL;
    }
    return app->plugin_styles[index].name;
}

static int host_get_play_history(void* host, yia_play_entry_t* out, int max)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL || out == NULL || max <= 0 || app->history_count == 0)
    {
        return 0;
    }
    /* 环形缓冲：最旧在 cursor，最新在 cursor-1（模 count） */
    int n = SDL_min(max, app->history_count);
    int oldest = (app->history_cursor + app->history_count - n) % app->history_count;
    for (int i = 0; i < n; i++)
    {
        int idx = (oldest + i) % app->history_count;
        out[i].path = app->history[idx].path;
        out[i].played_at = app->history[idx].played_at;
    }
    return n;
}

static int host_get_audio_format(void* host, int* out_bit_rate, int* out_sample_rate,
                                 int* out_channels, const char** out_codec)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL || app->player == NULL)
    {
        return 0;
    }
    return audio_player_get_format(app->player, out_bit_rate, out_sample_rate,
                                   out_channels, out_codec);
}

static int host_eq_save_preset(void* host, const char* name)
{
    return app_eq_preset_save((struct app_context_s*)host, name);
}

static int host_eq_load_preset(void* host, const char* name)
{
    return app_eq_preset_load((struct app_context_s*)host, name);
}

static int host_eq_preset_count(void* host)
{
    return app_eq_preset_count((struct app_context_s*)host);
}

static const char* host_eq_preset_name(void* host, int index)
{
    return app_eq_preset_name((struct app_context_s*)host, index);
}

static int host_register_hotkey(void* host, int key, int mod, int cmd_id)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL || key == 0)
    {
        return 0;
    }
    /* 同 key+mod 覆盖 */
    for (int i = 0; i < app->hotkey_count; i++)
    {
        if (app->hotkeys[i].key == key && app->hotkeys[i].mod == mod)
        {
            app->hotkeys[i].cmd_id = cmd_id;
            return 1;
        }
    }
    if (app->hotkey_count >= (int)(sizeof(app->hotkeys) / sizeof(app->hotkeys[0])))
    {
        return 0;
    }
    app->hotkeys[app->hotkey_count].key = key;
    app->hotkeys[app->hotkey_count].mod = mod;
    app->hotkeys[app->hotkey_count].cmd_id = cmd_id;
    app->hotkey_count++;
    return 1;
}

static int host_get_theme_count(void* host)
{
    (void)host;
    return theme_count();
}

static const char* host_get_theme_name(void* host, int index)
{
    (void)host;
    return theme_name_at(index);
}

static int host_get_theme(void* host)
{
    (void)host;
    return theme_index();
}

static void host_set_theme(void* host, int index)
{
    app_set_theme((struct app_context_s*)host, index);
}

static void host_get_ui_metrics(void* host, yia_ui_metrics_t* out)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL || out == NULL)
    {
        return;
    }
    SDL_zero(*out);

    float w = (float)render_gpu_get_width(app->renderer);
    float h = (float)render_gpu_get_height(app->renderer);
    if (w <= 0.0f || h <= 0.0f)
    {
        /* 首帧之前 swapchain 还没有尺寸：退回到窗口逻辑尺寸，再不行用基准值 */
        int win_w = 0;
        int win_h = 0;
        if (app->window != NULL)
        {
            SDL_GetWindowSize(app->window, &win_w, &win_h);
        }
        w = (float)win_w;
        h = (float)win_h;
        if (w <= 0.0f || h <= 0.0f)
        {
            w = 1280.0f;
            h = 800.0f;
        }
    }
    float s = w / 1280.0f;
    if (s < 0.85f)
    {
        s = 0.85f;
    }
    if (s > 1.8f)
    {
        s = 1.8f;
    }

    out->scale = s;
    out->width = w;
    out->height = h;
    out->safe_top = 24.0f * s;
    out->safe_bottom = h - 200.0f * s;
    out->bar_w = SDL_clamp(w * 0.66f, 360.0f, 1360.0f);
    out->bar_x = (w - out->bar_w) * 0.5f;
    out->bar_y = h - 66.0f * s;
    out->row_h = 58.0f * s;
    out->title_size = 19.0f * s;
    out->info_size = 12.0f * s;
    out->list_size = 16.0f * s;
}

static void host_set_window_size(void* host, int width, int height)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL || app->window == NULL)
    {
        return;
    }
    width = (int)SDL_clamp((float)width, 320.0f, 7680.0f);
    height = (int)SDL_clamp((float)height, 120.0f, 4320.0f);
    SDL_SetWindowSize(app->window, width, height);
}

static void host_toggle_fullscreen(void* host)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app != NULL)
    {
        window_frame_toggle_fullscreen(app);
    }
}

static void host_minimize_window(void* host)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app != NULL && app->window != NULL)
    {
        SDL_MinimizeWindow(app->window);
    }
}

static int host_get_track_info_at(void* host, int index, yia_track_info_t* out)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (app == NULL || out == NULL || index < 0 || index >= app->playlist_count)
    {
        return 0;
    }

    const char* path = app->playlist[index];
    struct track_meta_view_s meta;
    if (path == NULL || !track_meta_get(path, &meta))
    {
        return 0;
    }

    out->path = meta.path;
    out->title = meta.title;
    out->artist = meta.artist;
    out->album = meta.album;
    out->duration = meta.duration;
    out->index = index;
    out->count = app->playlist_count;
    return 1;
}

static int host_get_favorite_count(void* host)
{
    return ((struct app_context_s*)host)->favorites_count;
}

static const char* host_get_favorite_path(void* host, int index)
{
    struct app_context_s* app = (struct app_context_s*)host;
    if (index < 0 || index >= app->favorites_count)
    {
        return NULL;
    }
    return app->favorites[index];
}

static yia_host_api_t build_host_api(void)
{
    yia_host_api_t api;
    SDL_zero(api);
    api.size = (uint32_t)sizeof(api);
    api.api_version = YIA_PLUGIN_API_VERSION;

    api.play = host_play;
    api.pause = host_pause;
    api.toggle_pause = host_toggle_pause;
    api.next_track = host_next_track;
    api.prev_track = host_prev_track;
    api.seek = host_seek;
    api.get_position = host_get_position;
    api.get_duration = host_get_duration;
    api.get_state = host_get_state;
    api.get_volume = host_get_volume;
    api.set_volume = host_set_volume;
    api.get_speed = host_get_speed;
    api.set_speed = host_set_speed;
    api.get_loop_mode = host_get_loop_mode;
    api.set_loop_mode = host_set_loop_mode;

    api.get_track_count = host_get_track_count;
    api.get_current_index = host_get_current_index;
    api.get_track_path = host_get_track_path;
    api.load_track = host_load_track;
    api.add_paths = host_add_paths;

    api.get_track_info = host_get_track_info;
    api.get_lyrics_line_count = host_get_lyrics_line_count;
    api.get_lyrics_line_time = host_get_lyrics_line_time;
    api.get_lyrics_line_text = host_get_lyrics_line_text;
    api.find_lyrics_line = host_find_lyrics_line;

    api.get_spectrum_bars = host_get_spectrum_bars;
    api.get_spectrum_bar_count = host_get_spectrum_bar_count;
    api.get_spectrum_energy = host_get_spectrum_energy;
    api.get_waveform = host_get_waveform;

    api.get_config_int = host_get_config_int;
    api.get_config_float = host_get_config_float;
    api.get_config_string = host_get_config_string;

    api.draw_quad = host_draw_quad;
    api.draw_rounded_rect = host_draw_rounded_rect;
    api.draw_circle = host_draw_circle;
    api.draw_text = host_draw_text;
    api.measure_text = host_measure_text;
    api.get_window_size = host_get_window_size;

    api.toast = host_toast;
    api.log = host_log;
    api.log_ex = host_log_ex;
    api.alloc = host_alloc;
    api.free_fn = host_free;

    api.get_mouse_state = host_get_mouse_state;
    api.get_mouse_left = host_get_mouse_left;
    api.get_mouse_pressed = host_get_mouse_pressed;
    api.get_mouse_released = host_get_mouse_released;
    api.get_mouse_right = host_get_mouse_right;
    api.get_mouse_right_pressed = host_get_mouse_right_pressed;
    api.get_mouse_wheel = host_get_mouse_wheel;
    api.create_texture = host_create_texture;
    api.destroy_texture = host_destroy_texture;
    api.draw_texture = host_draw_texture;
    api.create_plugin_shader = host_create_plugin_shader;
    api.destroy_plugin_shader = host_destroy_plugin_shader;
    api.draw_plugin_shader = host_draw_plugin_shader;
    api.open_url = host_open_url;
    api.get_theme_color = host_get_theme_color;
    api.get_ui_text = host_get_ui_text;
    api.mark_plugin_ui_hover = host_mark_plugin_ui_hover;
    api.set_progress_dragging = host_set_progress_dragging;

    api.get_ab_active = host_get_ab_active;
    api.get_ab_start = host_get_ab_start;
    api.get_ab_end = host_get_ab_end;
    api.get_sleep_minutes = host_get_sleep_minutes;
    api.get_sleep_deadline = host_get_sleep_deadline;
    api.get_toast = host_get_toast;
    api.get_visual_style = host_get_visual_style;
    api.set_visual_style = host_set_visual_style;
    api.get_last_activity = host_get_last_activity;
    api.format_time = host_format_time;

    api.draw_triangle = host_draw_triangle;
    api.draw_colored_triangle = host_draw_colored_triangle;
    api.draw_gradient_quad = host_draw_gradient_quad;
    api.draw_ring_arc = host_draw_ring_arc;
    api.draw_rect_outline = host_draw_rect_outline;
    api.draw_text_ellipsized = host_draw_text_ellipsized;
    api.draw_text_ellipsized_dynamic = host_draw_text_ellipsized_dynamic;
    api.line_layout_create = host_line_layout_create;
    api.line_layout_destroy = host_line_layout_destroy;
    api.line_layout_draw = host_line_layout_draw;

    api.draw_text_aligned = host_draw_text_aligned;
    api.draw_text_dynamic = host_draw_text_dynamic;
    api.line_layout_width = host_line_layout_width;
    api.remove_track = host_remove_track;
    api.is_fullscreen = host_is_fullscreen;
    api.get_runtime_dir = host_get_runtime_dir;

    api.has_album_art = host_has_album_art;
    api.draw_album_art = host_draw_album_art;

    api.is_favorite = host_is_favorite;
    api.toggle_favorite = host_toggle_favorite;
    api.get_lyrics_offset = host_get_lyrics_offset;
    api.set_lyrics_offset = host_set_lyrics_offset;

    api.draw_album_art_ex = host_draw_album_art_ex;
    api.queue_move = host_queue_move;
    api.queue_remove = host_queue_remove;
    api.queue_shuffle = host_queue_shuffle;
    api.register_dsp = host_register_dsp;
    api.ui_menu = host_ui_menu;
    api.ui_text_input = host_ui_text_input;

    api.ui_button = host_ui_button;
    api.ui_checkbox = host_ui_checkbox;
    api.ui_slider = host_ui_slider;
    api.ui_progress_bar = host_ui_progress_bar;
    api.ui_badge = host_ui_badge;

    api.register_visual_style = host_register_visual_style;
    api.get_visual_style_count = host_get_visual_style_count;
    api.get_visual_style_name = host_get_visual_style_name;
    api.get_play_history = host_get_play_history;
    api.get_audio_format = host_get_audio_format;
    api.eq_save_preset = host_eq_save_preset;
    api.eq_load_preset = host_eq_load_preset;
    api.eq_preset_count = host_eq_preset_count;
    api.eq_preset_name = host_eq_preset_name;
    api.register_hotkey = host_register_hotkey;

    /* v12 */
    api.get_theme_count = host_get_theme_count;
    api.get_theme_name = host_get_theme_name;
    api.get_theme = host_get_theme;
    api.set_theme = host_set_theme;
    api.get_ui_metrics = host_get_ui_metrics;
    api.set_window_size = host_set_window_size;
    api.toggle_fullscreen = host_toggle_fullscreen;
    api.minimize_window = host_minimize_window;
    api.get_track_info_at = host_get_track_info_at;
    api.get_favorite_count = host_get_favorite_count;
    api.get_favorite_path = host_get_favorite_path;
    api.draw_rounded_rect_outline = host_draw_rounded_rect_outline;
    api.draw_line = host_draw_line;
    api.draw_text_shadow = host_draw_text_shadow;
    api.ui_tabs = host_ui_tabs;
    api.ui_slider_vertical = host_ui_slider_vertical;
    api.ui_tooltip = host_ui_tooltip;
    api.get_plugin_data_dir = host_get_plugin_data_dir;
    api.config_delete = host_config_delete;
    api.config_has = host_config_has;
    api.begin_text_input = host_begin_text_input;
    api.end_text_input = host_end_text_input;
    api.is_text_input_active = host_is_text_input_active;
    api.request_quit = host_request_quit;
    api.set_layer = host_set_layer;
    api.set_ui_alpha = host_set_ui_alpha;
    api.set_ui_offset = host_set_ui_offset;
    api.set_ui_scale = host_set_ui_scale;
    api.set_starfield = host_set_starfield;
    api.get_starfield = host_get_starfield;
    api.set_desktop_lyrics_style = host_set_desktop_lyrics_style;
    api.get_desktop_lyrics_style = host_get_desktop_lyrics_style;
    api.get_theme_color_at = host_get_theme_color_at;

    api.config_get = host_config_get;
    api.config_set = host_config_set;

    api.get_eq_band_count = host_get_eq_band_count;
    api.get_eq_gain = host_get_eq_gain;
    api.set_eq_gain = host_set_eq_gain;
    return api;
}

/* ---------- 加载 ---------- */

/* 按 priority 升序插入（稳定） */
static void insert_sorted(struct loaded_plugin_s* plugin)
{
    int i = g_plugins.count - 1;
    while (i >= 0 && g_plugins.items[i].desc->priority > plugin->desc->priority)
    {
        g_plugins.items[i + 1] = g_plugins.items[i];
        i--;
    }
    g_plugins.items[i + 1] = *plugin;
    g_plugins.count++;
}

static void try_load_plugin(struct app_context_s* app, const char* full_path, const char* file_name)
{
    struct loaded_plugin_s plugin;
    SDL_zero(plugin);
    SDL_strlcpy(plugin.file_name, file_name, sizeof(plugin.file_name));
    plugin.enabled = 1;

    plugin.handle = SDL_LoadObject(full_path);
    if (plugin.handle == NULL)
    {
        LOG_ERROR("plugin: 加载 %s 失败: %s（已跳过）", file_name, SDL_GetError());

        return;
    }

    yia_plugin_query_fn query = (yia_plugin_query_fn)SDL_LoadFunction(plugin.handle, YIA_PLUGIN_QUERY_SYMBOL);
    if (query == NULL)
    {
        LOG_ERROR("plugin: %s 缺少导出 %s（已跳过）", file_name, YIA_PLUGIN_QUERY_SYMBOL);

        SDL_UnloadObject(plugin.handle);
        return;
    }

    /* 版本协商：先按宿主版本询问；旧插件若只认自己编译时的版本会返回 NULL，
       此时逐级回退，直到某版插件返回与之匹配的 desc。
       ABI 只允许在表尾追加字段，旧插件读取的仍是同一前缀，因此按前缀兼容加载。 */
    plugin.desc = NULL;
    uint32_t negotiated = 0;
    for (uint32_t version = YIA_PLUGIN_API_VERSION; version >= 1; version--)
    {
        const yia_plugin_desc_t* candidate = query(version);
        if (candidate != NULL && candidate->api_version == version)
        {
            plugin.desc = (yia_plugin_desc_t*)candidate;
            negotiated = version;
            break;
        }
        if (candidate != NULL && candidate->api_version > YIA_PLUGIN_API_VERSION)
        {
            break;   /* 插件比宿主新：不支持 */
        }
    }
    if (plugin.desc == NULL)
    {
        LOG_ERROR("plugin: %s 接口版本不兼容（宿主 v%u，已跳过）",
                  file_name, YIA_PLUGIN_API_VERSION);

        SDL_UnloadObject(plugin.handle);
        return;
    }
    if (negotiated != YIA_PLUGIN_API_VERSION)
    {
        LOG_INFO("plugin: %s 使用旧接口 v%u（宿主 v%u，按前缀兼容加载）",
                 file_name, negotiated, YIA_PLUGIN_API_VERSION);
    }
    if (plugin.desc->name == NULL || plugin.desc->name[0] == '\0' || plugin.desc->create == NULL)
    {
        LOG_ERROR("plugin: %s 描述不完整（缺 name 或 create，已跳过）", file_name);

        SDL_UnloadObject(plugin.handle);
        return;
    }

    if (g_plugins.count >= YIA_MAX_PLUGINS)
    {
        LOG_ERROR("plugin: 插件数量已达上限 %d，%s 未加载", YIA_MAX_PLUGINS, file_name);

        SDL_UnloadObject(plugin.handle);
        return;
    }

    /* create 阶段同样纳入崩溃隔离（README 承诺"任何一步失败都禁用该 DLL"）；
     * userdata 声明为 volatile，确保 __except 后读到的仍是内存中的真实值 */
    void* volatile userdata = NULL;
    YIA_SAFE_BEGIN(plugin, "create")
    {
        userdata = plugin.desc->create(&g_plugins.host_api, app, (uint32_t)sizeof(yia_host_api_t));
    }
    YIA_SAFE_END(&plugin, "create")
    plugin.userdata = userdata;
    if (plugin.userdata == NULL)
    {
        LOG_ERROR("plugin: %s（%s）create 失败（已跳过）", file_name, plugin.desc->name);

        SDL_UnloadObject(plugin.handle);
        return;
    }

    LOG_INFO("plugin: 已加载 %s v%s by %s（优先级 %d）",

            plugin.desc->name,
            plugin.desc->version != NULL ? plugin.desc->version : "?",
            plugin.desc->author != NULL ? plugin.desc->author : "?",
            plugin.desc->priority);

    insert_sorted(&plugin);
}

int plugins_loaded(void)
{
    return g_plugins.count > 0;
}

int plugins_init(struct app_context_s* app)
{
    SDL_zero(g_plugins);
    g_plugins.app = app;
    g_plugins.host_api = build_host_api();
    plugin_cfg_load();

    /* 配置开关：plugins = 0 时完全禁用扫描 */
    const char* base_path = SDL_GetBasePath();
    if (base_path == NULL || app->config.plugins_enabled == 0)
    {
        return 0;
    }

    char plugins_dir[YIA_UTILS_MAX_PATH];
    SDL_snprintf(plugins_dir, sizeof(plugins_dir), "%splugins", base_path);

    /* 白名单 plugins/plugins.list（可选）：每行一个 DLL 文件名，# 注释。
       存在时仅加载列出的插件；不存在时加载目录内全部 DLL。
       builtin_ui.dll 不受白名单管理：仅由 yiamusic.ini 的 builtin_ui 开关独立控制，
       plugins.list 无需（也不应）列出它。
       （独立于 plugins.cfg —— 那是插件共享配置的存储，勿混用） */
    char cfg_path[YIA_UTILS_MAX_PATH];
    SDL_snprintf(cfg_path, sizeof(cfg_path), "%splugins/plugins.list", base_path);

    char** whitelist = NULL;
    int whitelist_count = 0;
    size_t cfg_size = 0;
    char* cfg_text = SDL_LoadFile(cfg_path, &cfg_size);
    if (cfg_text != NULL)
    {
        cfg_text[cfg_size] = 0;
        char* cursor = cfg_text;
        while (*cursor != 0)
        {
            char* line_end = SDL_strchr(cursor, '\n');
            char* token = cursor;
            int length = line_end != NULL ? (int)(line_end - cursor) : (int)SDL_strlen(cursor);
            while (length > 0 && (token[length - 1] == '\r' || token[length - 1] == ' '))
            {
                length--;
            }
            /* 前导空格/制表符裁剪：兼容缩进书写（"  #comment" 也应跳过） */
            while (length > 0 && (token[0] == ' ' || token[0] == '\t'))
            {
                token++;
                length--;
            }
            if (length > 0 && token[0] != '#' && token[0] != ';')
            {
                char* copy = yia_malloc((size_t)length + 1);
                if (copy != NULL)
                {
                    SDL_memcpy(copy, token, (size_t)length);
                    copy[length] = 0;
                    char** grown = (char**)yia_realloc(whitelist,
                                                       (size_t)(whitelist_count + 1) * sizeof(char*));
                    if (grown != NULL)
                    {
                        whitelist = grown;
                        whitelist[whitelist_count] = copy;
                        whitelist_count++;
                    }
                    else
                    {
                        yia_free(copy);
                    }
                }
            }
            cursor = line_end != NULL ? line_end + 1 : NULL;
        }
        SDL_free(cfg_text);
    }
    if (whitelist_count > 0)
    {
        LOG_INFO("plugin: 白名单已启用（%d 项）", whitelist_count);
    }

    int count = 0;
    char** names = SDL_GlobDirectory(plugins_dir, YIA_PLUGIN_GLOB, 0, &count);
    if (names == NULL)
    {
        for (int i = 0; i < whitelist_count; i++)
        {
            yia_free(whitelist[i]);
        }
        yia_free(whitelist);
        return 0;   /* 无插件目录属正常情况 */
    }

    for (int i = 0; i < count; i++)
    {
        int is_builtin_ui = SDL_strcasecmp(names[i], YIA_BUILTIN_UI_FILE) == 0;
        if (!app->config.builtin_ui && is_builtin_ui)
        {
            LOG_INFO("plugin: %s 按配置跳过（builtin_ui = 0）", YIA_BUILTIN_UI_FILE);
            continue;
        }
        if (whitelist_count > 0)
        {
            /* 内置 UI 豁免白名单：仅由 builtin_ui 配置键决定，避免 plugins.list 误杀/重复控制 */
            int allowed = is_builtin_ui;
            for (int w = 0; !allowed && w < whitelist_count; w++)
            {
                if (SDL_strcasecmp(whitelist[w], names[i]) == 0)
                {
                    allowed = 1;
                    break;
                }
            }
            if (!allowed)
            {
                LOG_INFO("plugin: %s 不在白名单（按配置跳过）", names[i]);
                continue;
            }
        }
        char full_path[YIA_UTILS_MAX_PATH];
        utils_join_path(plugins_dir, names[i], full_path, sizeof(full_path));
        try_load_plugin(app, full_path, names[i]);
    }
    SDL_free(names);
    for (int i = 0; i < whitelist_count; i++)
    {
        yia_free(whitelist[i]);
    }
    yia_free(whitelist);

    if (g_plugins.count > 0)
    {
        LOG_INFO("plugin: 共加载 %d 个插件", g_plugins.count);

        plugins_notify(app, YIA_EVENT_STARTUP, NULL);
    }
    return g_plugins.count;
}

void plugins_shutdown(struct app_context_s* app)
{
    (void)app;
    plugin_cfg_free();
    if (g_plugins.count == 0)
    {
        return;
    }

    plugins_notify(app, YIA_EVENT_SHUTDOWN, NULL);

    /* 按 priority 逆序销毁（后加载的先销毁） */
    for (int i = g_plugins.count - 1; i >= 0; i--)
    {
        struct loaded_plugin_s* plugin = &g_plugins.items[i];
        if (plugin->desc != NULL && plugin->desc->destroy != NULL && plugin->userdata != NULL)
        {
#ifdef _MSC_VER
            __try
            {
                plugin->desc->destroy(plugin->userdata);
            }
            __except (crash_disable(plugin, "destroy", GetExceptionCode()))
            {
            }
#else
            plugin->desc->destroy(plugin->userdata);
#endif
        }
        if (plugin->handle != NULL)
        {
            SDL_UnloadObject(plugin->handle);
        }
    }
    SDL_zero(g_plugins);
}

/* ---------- 回调分发 ---------- */

void plugins_notify(struct app_context_s* app, int event, const void* data)
{
    (void)app;
    for (int i = 0; i < g_plugins.count; i++)
    {
        struct loaded_plugin_s* plugin = &g_plugins.items[i];
        if (!plugin->enabled || plugin->desc->cbs.on_event == NULL)
        {
            continue;
        }
        YIA_SAFE_BEGIN(plugin, "on_event")
        {
            plugin->desc->cbs.on_event(plugin->userdata, event, data);
        }
        YIA_SAFE_END(plugin, "on_event")
    }
}

void plugins_notify_metadata(struct app_context_s* app, const yia_track_info_t* info)
{
    (void)app;
    for (int i = 0; i < g_plugins.count; i++)
    {
        struct loaded_plugin_s* plugin = &g_plugins.items[i];
        if (!plugin->enabled || plugin->desc->cbs.on_metadata == NULL)
        {
            continue;
        }
        YIA_SAFE_BEGIN(plugin, "on_metadata")
        {
            plugin->desc->cbs.on_metadata(plugin->userdata, info);
        }
        YIA_SAFE_END(plugin, "on_metadata")
    }
}

/* v3：每帧频谱广播（bars/peaks 归宿主所有，仅本次回调有效） */
void plugins_notify_spectrum(struct app_context_s* app, const float* bars, int bar_count,
                             const float* peaks, float energy)
{
    (void)app;
    for (int i = 0; i < g_plugins.count; i++)
    {
        struct loaded_plugin_s* plugin = &g_plugins.items[i];
        if (!plugin->enabled || plugin->desc->cbs.on_spectrum == NULL)
        {
            continue;
        }
        YIA_SAFE_BEGIN(plugin, "on_spectrum")
        {
            plugin->desc->cbs.on_spectrum(plugin->userdata, bars, bar_count, peaks, energy);
        }
        YIA_SAFE_END(plugin, "on_spectrum")
    }
}

int plugins_handle_key(struct app_context_s* app, int key, int scancode, int mod, int repeat)
{
    (void)app;
    for (int i = 0; i < g_plugins.count; i++)
    {
        struct loaded_plugin_s* plugin = &g_plugins.items[i];
        if (!plugin->enabled || plugin->desc->cbs.on_key == NULL)
        {
            continue;
        }
        int consumed = 0;
        YIA_SAFE_BEGIN(plugin, "on_key")
        {
            consumed = plugin->desc->cbs.on_key(plugin->userdata, key, scancode, mod, repeat);
        }
        YIA_SAFE_END(plugin, "on_key")
        if (consumed)
        {
            return 1;
        }
    }
    return 0;
}

void plugins_background(struct app_context_s* app, double time_seconds)
{
    if (g_plugins.count == 0)
    {
        return;
    }
    int window_w = render_gpu_get_width(app->renderer);
    int window_h = render_gpu_get_height(app->renderer);

    for (int i = 0; i < g_plugins.count; i++)
    {
        struct loaded_plugin_s* plugin = &g_plugins.items[i];
        if (!plugin->enabled || plugin->desc->cbs.on_background == NULL)
        {
            continue;
        }
        YIA_SAFE_BEGIN(plugin, "on_background")
        {
            plugin->desc->cbs.on_background(plugin->userdata, app,
                                            (float)window_w, (float)window_h, time_seconds);
        }
        YIA_SAFE_END(plugin, "on_background")
    }
}

void plugins_frame(struct app_context_s* app, double time_seconds)
{
    if (g_plugins.count == 0)
    {
        app->mouse_over_plugin = 0;
        return;
    }

    /* 帧首复位：本帧由组件按悬停重新置位；事件层读取的是上一帧结果 */
    app->mouse_over_plugin = 0;

    int window_w = render_gpu_get_width(app->renderer);
    int window_h = render_gpu_get_height(app->renderer);

    for (int i = 0; i < g_plugins.count; i++)
    {
        struct loaded_plugin_s* plugin = &g_plugins.items[i];
        if (!plugin->enabled || plugin->desc->cbs.on_draw == NULL)
        {
            continue;
        }
        YIA_SAFE_BEGIN(plugin, "on_draw")
        {
            plugin->desc->cbs.on_draw(plugin->userdata, app, (float)window_w, (float)window_h, time_seconds);
        }
        YIA_SAFE_END(plugin, "on_draw")
    }
}

#include "config/settings.h"
#include "app/theme.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#define YIA_SETTINGS_PATH_MAX 1024

static float clampf(float v, float lo, float hi)
{
    if (v < lo)
    {
        return lo;
    }
    if (v > hi)
    {
        return hi;
    }
    return v;
}

static int clampi(int v, int lo, int hi)
{
    if (v < lo)
    {
        return lo;
    }
    if (v > hi)
    {
        return hi;
    }
    return v;
}

void settings_init(struct app_settings_s* settings)
{
    if (settings != NULL)
    {
        SDL_zero(*settings);
    }
}

static void settings_set_line(struct app_settings_s* settings, const char* key, const char* value)
{
    if (SDL_strcasecmp(key, "theme") == 0)
    {
        settings->has_theme = 1;
        settings->theme = clampi(SDL_atoi(value), 0, YIA_THEME_COUNT - 1);
    }
    else if (SDL_strcasecmp(key, "lang") == 0)
    {
        settings->has_lang = 1;
        settings->lang = clampi(SDL_atoi(value), 0, YIA_LANG_COUNT - 1);
    }
    else if (SDL_strcasecmp(key, "volume") == 0)
    {
        settings->has_volume = 1;
        settings->volume = clampf((float)SDL_atof(value), 0.0f, 1.0f);
    }
    else if (SDL_strcasecmp(key, "loop_mode") == 0)
    {
        settings->has_loop_mode = 1;
        settings->loop_mode = clampi(SDL_atoi(value), 0, APP_LOOP_MODE_COUNT - 1);
    }
    else if (SDL_strcasecmp(key, "visual_style") == 0)
    {
        settings->has_visual_style = 1;
        settings->visual_style = clampi(SDL_atoi(value), 0, APP_VISUAL_STYLE_COUNT - 1);
    }
    else if (SDL_strcasecmp(key, "desktop_lyrics") == 0)
    {
        settings->has_desktop_lyrics = 1;
        settings->desktop_lyrics = SDL_atoi(value) != 0;
    }
    else if (SDL_strcasecmp(key, "window_x") == 0)
    {
        settings->has_window_pos = 1;
        settings->window_x = SDL_atoi(value);
    }
    else if (SDL_strcasecmp(key, "window_y") == 0)
    {
        settings->has_window_pos = 1;
        settings->window_y = SDL_atoi(value);
    }
    else if (SDL_strcasecmp(key, "window_width") == 0)
    {
        settings->has_window_size = 1;
        settings->window_width = clampi(SDL_atoi(value), 800, 7680);
    }
    else if (SDL_strcasecmp(key, "window_height") == 0)
    {
        settings->has_window_size = 1;
        settings->window_height = clampi(SDL_atoi(value), 500, 4320);
    }
}

int settings_load(struct app_settings_s* settings, const char* path)
{
    if (settings == NULL || path == NULL)
    {
        return -1;
    }
    settings_init(settings);

    size_t size = 0;
    char* text = (char*)SDL_LoadFile(path, &size);
    if (text == NULL || size == 0)
    {
        SDL_free(text);
        return -1;
    }

    char* line = text;
    while (line != NULL && *line != '\0')
    {
        char* next = SDL_strchr(line, '\n');
        if (next != NULL)
        {
            *next = '\0';
            next++;
        }

        /* 去首尾空白与 \r */
        while (*line == ' ' || *line == '\t' || *line == '\r')
        {
            line++;
        }
        char* end = line + SDL_strlen(line);
        while (end > line && (end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t'))
        {
            *--end = '\0';
        }

        if (*line != '\0' && *line != '#' && *line != ';')
        {
            char* equals = SDL_strchr(line, '=');
            if (equals != NULL)
            {
                char* key = line;
                *equals = '\0';
                char* value = equals + 1;
                while (*value == ' ' || *value == '\t')
                {
                    value++;
                }
                char* key_end = key + SDL_strlen(key);
                while (key_end > key && (key_end[-1] == ' ' || key_end[-1] == '\t'))
                {
                    *--key_end = '\0';
                }
                settings_set_line(settings, key, value);
            }
        }
        line = next;
    }

    SDL_free(text);
    return 0;
}

int settings_save(const struct app_settings_s* settings, const char* path)
{
    if (settings == NULL || path == NULL)
    {
        return -1;
    }

    char tmp_path[YIA_SETTINGS_PATH_MAX];
    if (SDL_snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path) >= (int)sizeof(tmp_path))
    {
        return -1;
    }

    SDL_IOStream* io = SDL_IOFromFile(tmp_path, "wb");
    if (io == NULL)
    {
        return -1;
    }

    char buffer[512];
    int length = SDL_snprintf(buffer, sizeof(buffer),
                              "# yiamusic runtime settings (auto-generated)\n"
                              "version=1\n"
                              "theme=%d\n"
                              "lang=%d\n"
                              "volume=%.3f\n"
                              "loop_mode=%d\n"
                              "visual_style=%d\n"
                              "desktop_lyrics=%d\n"
                              "window_x=%d\n"
                              "window_y=%d\n"
                              "window_width=%d\n"
                              "window_height=%d\n",
                              settings->has_theme ? settings->theme : 0,
                              settings->has_lang ? settings->lang : 0,
                              settings->has_volume ? settings->volume : 0.8f,
                              settings->has_loop_mode ? settings->loop_mode : 1,
                              settings->has_visual_style ? settings->visual_style : 1,
                              settings->has_desktop_lyrics ? (settings->desktop_lyrics ? 1 : 0) : 0,
                              settings->window_x,
                              settings->window_y,
                              settings->has_window_size ? settings->window_width : 1280,
                              settings->has_window_size ? settings->window_height : 800);

    if (length < 0)
    {
        SDL_CloseIO(io);
        SDL_RemovePath(tmp_path);
        return -1;
    }

    bool written = SDL_WriteIO(io, buffer, (size_t)length) == (size_t)length;
    SDL_CloseIO(io);
    if (!written)
    {
        SDL_RemovePath(tmp_path);
        return -1;
    }

    if (!SDL_RenamePath(tmp_path, path))
    {
        /* Windows 上目标存在时 rename 可能失败：删掉再试一次 */
        SDL_RemovePath(path);
        if (!SDL_RenamePath(tmp_path, path))
        {
            SDL_RemovePath(tmp_path);
            return -1;
        }
    }
    return 0;
}

void settings_apply(const struct app_settings_s* settings, struct app_config_s* config)
{
    if (settings == NULL || config == NULL)
    {
        return;
    }

    if (!(config->explicit_mask & CFG_EXPLICIT_THEME) && settings->has_theme)
    {
        config->theme = settings->theme;
    }
    if (!(config->explicit_mask & CFG_EXPLICIT_LANG) && settings->has_lang)
    {
        config->lang = settings->lang;
    }
    if (!(config->explicit_mask & CFG_EXPLICIT_VOLUME) && settings->has_volume)
    {
        config->default_volume = clampf(settings->volume, 0.0f, 1.0f);
    }
    if (!(config->explicit_mask & CFG_EXPLICIT_LOOP) && settings->has_loop_mode)
    {
        config->loop_mode = (enum app_loop_mode)clampi(settings->loop_mode, 0, APP_LOOP_MODE_COUNT - 1);
    }
    if (!(config->explicit_mask & CFG_EXPLICIT_VISUAL) && settings->has_visual_style)
    {
        config->visual_style = (enum app_visual_style)clampi(settings->visual_style, 0, APP_VISUAL_STYLE_COUNT - 1);
    }
    if (!(config->explicit_mask & CFG_EXPLICIT_DESKTOP_LYRICS) && settings->has_desktop_lyrics)
    {
        config->desktop_lyrics = settings->desktop_lyrics ? 1 : 0;
    }
    if (!(config->explicit_mask & CFG_EXPLICIT_WINDOW_SIZE) && settings->has_window_size)
    {
        config->window_width = clampi(settings->window_width, 800, 7680);
        config->window_height = clampi(settings->window_height, 500, 4320);
    }
    if (!(config->explicit_mask & CFG_EXPLICIT_WINDOW_POS) && settings->has_window_pos)
    {
        config->window_x = settings->window_x;
        config->window_y = settings->window_y;
    }
}

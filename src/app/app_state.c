#include "app/app_state.h"

#include "app/app.h"
#include "app/theme.h"
#include "audio/audio_player.h"
#include "config/settings.h"
#include "utils/logger.h"
#include "utils/utils.h"

#include <SDL3/SDL.h>

void app_state_load_settings(struct app_context_s* app)
{
    if (app == NULL)
    {
        return;
    }
    const char* base_path = SDL_GetBasePath();
    if (base_path == NULL)
    {
        return;
    }

    char settings_path[YIA_UTILS_MAX_PATH];
    SDL_snprintf(settings_path, sizeof(settings_path), "%syiamusic.settings", base_path);

    struct app_settings_s settings;
    if (settings_load(&settings, settings_path) == 0)
    {
        settings_apply(&settings, &app->config);
    }
}

void app_state_save_settings(const struct app_context_s* app)
{
    if (app == NULL || app->window == NULL)
    {
        return;
    }
    const char* base_path = SDL_GetBasePath();
    if (base_path == NULL)
    {
        return;
    }

    struct app_settings_s settings;
    settings_init(&settings);
    settings.has_theme = 1;
    settings.theme = theme_index();
    settings.has_lang = 1;
    settings.lang = theme_lang();
    settings.has_volume = 1;
    settings.volume = app->volume;
    settings.has_loop_mode = 1;
    settings.loop_mode = (int)app->config.loop_mode;
    settings.has_visual_style = 1;
    settings.visual_style = (int)app->config.visual_style;
    settings.has_desktop_lyrics = 1;
    settings.desktop_lyrics = app->config.desktop_lyrics;

    SDL_WindowFlags flags = SDL_GetWindowFlags(app->window);
    if (!(flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_MAXIMIZED)))
    {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        SDL_GetWindowPosition(app->window, &x, &y);
        SDL_GetWindowSize(app->window, &w, &h);
        if (w >= 800 && h >= 500)
        {
            settings.has_window_pos = 1;
            settings.window_x = x;
            settings.window_y = y;
            settings.has_window_size = 1;
            settings.window_width = w;
            settings.window_height = h;
        }
    }

    char path[YIA_UTILS_MAX_PATH];
    SDL_snprintf(path, sizeof(path), "%syiamusic.settings", base_path);
    if (settings_save(&settings, path) != 0)
    {
        LOG_WARN("app: 保存运行时设置失败");
    }
}

void app_state_save_playback(const struct app_context_s* app)
{
    if (app == NULL)
    {
        return;
    }
    const char* base_path = SDL_GetBasePath();
    if (base_path == NULL || app->playlist_count == 0 || app->current_index < 0)
    {
        return;
    }
    char state_path[YIA_UTILS_MAX_PATH];
    SDL_snprintf(state_path, sizeof(state_path), "%syiamusic.state", base_path);

    SDL_IOStream* io = SDL_IOFromFile(state_path, "w");
    if (io == NULL)
    {
        return;
    }
    char line[128];
    SDL_snprintf(line, sizeof(line), "%d\n%.3f\n", app->current_index,
                 audio_player_get_position(app->player));
    SDL_WriteIO(io, line, SDL_strlen(line));
    SDL_CloseIO(io);
}

int app_state_restore_playback(struct app_context_s* app)
{
    if (app == NULL)
    {
        return 0;
    }
    const char* base_path = SDL_GetBasePath();
    if (base_path == NULL || app->playlist_count == 0)
    {
        return 0;
    }
    char state_path[YIA_UTILS_MAX_PATH];
    SDL_snprintf(state_path, sizeof(state_path), "%syiamusic.state", base_path);

    size_t size = 0;
    char* text = SDL_LoadFile(state_path, &size);
    if (text == NULL)
    {
        return 0;
    }
    text[size] = 0;

    int index = SDL_atoi(text);
    double position = 0.0;
    char* newline = SDL_strchr(text, '\n');
    if (newline != NULL)
    {
        position = SDL_atof(newline + 1);
    }
    SDL_free(text);

    if (index < 0 || index >= app->playlist_count)
    {
        return 0;
    }
    app_load_track(app, index, 1);
    if (position > 1.0)
    {
        app_seek_to(app, position);
    }
    LOG_INFO("app: 已恢复上次播放（第 %d 首，%.0f 秒处）", index + 1, position);
    return 1;
}

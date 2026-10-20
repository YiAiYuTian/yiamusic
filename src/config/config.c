#include "config/config.h"
#include "utils/std.h"
#include "utils/logger.h"
#include "utils/memory.h"

#include <SDL3/SDL.h>

/* 去掉一行首尾的空白字符，返回起始指针并通过长度参数返回有效长度 */
static const char* trim_line(const char* line, int* length)
{
    int begin = 0;
    int end = (int)yia_strlen(line) - 1;

    while (line[begin] == ' ' || line[begin] == '\t' || line[begin] == '\r' || line[begin] == '\n')
    {
        begin++;
    }
    while (end >= begin && (line[end] == ' ' || line[end] == '\t' || line[end] == '\r' || line[end] == '\n'))
    {
        end--;
    }
    *length = end - begin + 1;
    return line + begin;
}

void config_set_defaults(struct app_config_s* config)
{
    YIA_ZERO(*config);

    config->window_width = 1280;
    config->window_height = 800;
    config->window_x = -1;
    config->window_y = -1;
    config->vsync_enabled = 1;

    config->fft_size = 2048;
    config->spectrum_bar_count = 72;
    config->spectrum_sensitivity = 1.0f;
    config->spectrum_attack = 0.65f;
    config->spectrum_release = 0.88f;

    config->default_volume = 0.80f;
    config->loop_mode = APP_LOOP_ALL;
    config->visual_style = APP_VISUAL_COMET;

    config->stars_enabled = 1;
    config->stars_density = 0.2f;
    config->stars_twinkle = 0.85f;
    config->stars_speed = 1.0f;
    config->stars_brightness = 1.0f;
    config->stars_meteor = 0.35f;
    config->stars_nebula = 0.25f;


    config->eq_enabled = 0;
    config->eq_preamp = 0.0f;   /* eq_gain 由 YIA_ZERO 清零 = 全段直通 */

    config->font_size_title = 26;
    config->font_size_info = 17;
    config->font_size_toast = 19;
    config->font_size_list = 16;

    config->toast_lifetime_ms = 2200;
    config->plugins_enabled = 1;
    config->builtin_ui = 1;
    config->builtin_background = 1;
    config->theme = 0;
    config->lang = 0;
}

int config_load_file(struct app_config_s* config, const char* path)
{
    SDL_IOStream* io = yia_io_open(path, "rb");
    if (io == NULL)
    {
        return -1;
    }

    /* 整个文件读进内存后逐行解析（ini 通常只有几 KB） */
    Sint64 file_size = yia_io_size(io);
    if (file_size <= 0 || file_size > 64 * 1024)
    {
        yia_io_close(io);
        return -1;
    }

    char* buffer = (char*)yia_malloc((size_t)file_size + 1);
    if (buffer == NULL)
    {
        yia_io_close(io);
        return -1;
    }

    size_t read_bytes = yia_io_read(io, buffer, (size_t)file_size);
    yia_io_close(io);
    buffer[read_bytes] = '\0';

    /* Windows 记事本可能保存为 UTF-8 BOM；跳过 BOM，否则第一个键永远匹配不到 */
    char* text = buffer;
    if (read_bytes >= 3 && (unsigned char)text[0] == 0xEF &&
        (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF)
    {
        text += 3;
    }

    char* line = text;
    while (line != NULL && *line != '\0')
    {
        char* next = yia_strchr(line, '\n');
        if (next != NULL)
        {
            *next = '\0';
            next++;
        }

        int length = 0;
        const char* clean = trim_line(line, &length);

        if (length > 0 && clean[0] != '#' && clean[0] != ';')
        {
            char key[96];
            char value[256];
            key[0] = '\0';
            value[0] = '\0';

            const char* equals = yia_strchr(clean, '=');
            if (equals != NULL)
            {
                int key_length = (int)(equals - clean);
                int value_length = (int)yia_strlen(equals + 1);
                if (key_length > 0)
                {
                    if (key_length >= (int)sizeof(key))
                    {
                        key_length = (int)sizeof(key) - 1;
                    }
                    if (value_length >= (int)sizeof(value))
                    {
                        value_length = (int)sizeof(value) - 1;
                    }
                    yia_memcpy(key, clean, (size_t)key_length);
                    key[key_length] = '\0';
                    /* 键尾空白裁剪：兼容 "key = value" 写法（此前带空格的键永不匹配） */
                    while (key_length > 0 && (key[key_length - 1] == ' ' || key[key_length - 1] == '\t'))
                    {
                        key[--key_length] = '\0';
                    }

                    const char* value_start = equals + 1;
                    int value_clean_length = 0;
                    const char* value_trim = trim_line(value_start, &value_clean_length);
                    if (value_clean_length > (int)sizeof(value) - 1)
                    {
                        value_clean_length = (int)sizeof(value) - 1;
                    }
                    if (value_clean_length > 0)
                    {
                        yia_memcpy(value, value_trim, (size_t)value_clean_length);
                    }
                    value[value_clean_length] = '\0';
                }
            }

            /* 去掉行尾注释：模板里常见 "theme = ink  # 可选值..."。
               只有前面是空格/制表符的 # 或 ; 才视为注释，避免误伤路径中的字符。 */
            char* comment = value;
            while (*comment != '\0' && *comment != '#' && *comment != ';')
            {
                comment++;
            }
            if (*comment != '\0' &&
                (comment == value || comment[-1] == ' ' || comment[-1] == '\t'))
            {
                *comment = '\0';
            }
            int value_length_final = (int)yia_strlen(value);
            while (value_length_final > 0 &&
                   (value[value_length_final - 1] == ' ' || value[value_length_final - 1] == '\t' ||
                    value[value_length_final - 1] == '\r' || value[value_length_final - 1] == '\n'))
            {
                value[--value_length_final] = '\0';
            }

            if (key[0] != '\0' && value[0] != '\0')
            {
                if (yia_strcasecmp(key, "theme") == 0)
                {
                    if (yia_strcasecmp(value, "ink") == 0 ||
                        yia_strcasecmp(value, "水墨") == 0 ||
                        yia_strcasecmp(value, "midnight") == 0)
                    {
                        config->theme = 1;
                    }
                    else if (yia_strcasecmp(value, "celadon") == 0 ||
                             yia_strcasecmp(value, "青瓷") == 0 ||
                             yia_strcasecmp(value, "teal") == 0)
                    {
                        config->theme = 2;
                    }
                    else if (yia_strcasecmp(value, "dusk") == 0 ||
                             yia_strcasecmp(value, "暮山") == 0 ||
                             yia_strcasecmp(value, "violet") == 0)
                    {
                        config->theme = 3;
                    }
                    else if (yia_strcasecmp(value, "plum") == 0 ||
                             yia_strcasecmp(value, "梅影") == 0 ||
                             yia_strcasecmp(value, "sakura") == 0)
                    {
                        config->theme = 4;
                    }
                    else if (yia_strcasecmp(value, "paper") == 0 ||
                             yia_strcasecmp(value, "纸白") == 0)
                    {
                        config->theme = 5;
                    }
                    else
                    {
                        config->theme = 0;
                    }
                    config->explicit_mask |= CFG_EXPLICIT_THEME;
                }
                else if (yia_strcasecmp(key, "lang") == 0)
                {
                    config->lang = yia_strcasecmp(value, "en") == 0 ? 1 : 0;
                    config->explicit_mask |= CFG_EXPLICIT_LANG;
                }
                else if (yia_strcasecmp(key, "window_width") == 0)
                {
                    config->window_width = SDL_clamp(SDL_atoi(value), 800, 7680);
                    config->explicit_mask |= CFG_EXPLICIT_WINDOW_SIZE;
                }
                else if (yia_strcasecmp(key, "window_height") == 0)
                {
                    config->window_height = SDL_clamp(SDL_atoi(value), 500, 4320);
                    config->explicit_mask |= CFG_EXPLICIT_WINDOW_SIZE;
                }
                else if (yia_strcasecmp(key, "window_x") == 0)
                {
                    config->window_x = SDL_atoi(value);
                    config->explicit_mask |= CFG_EXPLICIT_WINDOW_POS;
                }
                else if (yia_strcasecmp(key, "window_y") == 0)
                {
                    config->window_y = SDL_atoi(value);
                    config->explicit_mask |= CFG_EXPLICIT_WINDOW_POS;
                }
                else if (yia_strcasecmp(key, "vsync") == 0)
                {
                    config->vsync_enabled = SDL_atoi(value) != 0;
                }
                else if (yia_strcasecmp(key, "plugins") == 0 || yia_strcasecmp(key, "plugins_enabled") == 0)
                {
                    config->plugins_enabled = SDL_atoi(value) != 0;
                }
                else if (yia_strcasecmp(key, "builtin_ui") == 0)
                {
                    config->builtin_ui = SDL_atoi(value) != 0;
                }
                else if (yia_strcasecmp(key, "builtin_background") == 0)
                {
                    config->builtin_background = SDL_atoi(value) != 0;
                }
                else if (yia_strcasecmp(key, "fft_size") == 0)
                {
                    int fft_size = SDL_atoi(value);
                    if (fft_size >= 512 && fft_size <= 8192 && (fft_size & (fft_size - 1)) == 0)
                    {
                        config->fft_size = fft_size;
                    }
                }
                else if (yia_strcasecmp(key, "spectrum_bars") == 0)
                {
                    config->spectrum_bar_count = SDL_clamp(SDL_atoi(value), 16, 128);
                }
                else if (yia_strcasecmp(key, "spectrum_sensitivity") == 0)
                {
                    config->spectrum_sensitivity = SDL_clamp((float)SDL_atof(value), 0.2f, 4.0f);
                }
                else if (yia_strcasecmp(key, "spectrum_attack") == 0)
                {
                    config->spectrum_attack = SDL_clamp((float)SDL_atof(value), 0.05f, 1.0f);
                }
                else if (yia_strcasecmp(key, "spectrum_release") == 0)
                {
                    config->spectrum_release = SDL_clamp((float)SDL_atof(value), 0.5f, 0.995f);
                }
                else if (yia_strcasecmp(key, "default_volume") == 0)
                {
                    config->default_volume = SDL_clamp((float)SDL_atof(value), 0.0f, 1.0f);
                    config->explicit_mask |= CFG_EXPLICIT_VOLUME;
                }
                else if (yia_strcasecmp(key, "loop_mode") == 0)
                {
                    if (yia_strcasecmp(value, "all") == 0)
                    {
                        config->loop_mode = APP_LOOP_ALL;
                    }
                    else if (yia_strcasecmp(value, "one") == 0)
                    {
                        config->loop_mode = APP_LOOP_ONE;
                    }
                    else if (yia_strcasecmp(value, "random") == 0 || yia_strcasecmp(value, "shuffle") == 0)
                    {
                        config->loop_mode = APP_LOOP_RANDOM;
                    }
                    else
                    {
                        config->loop_mode = APP_LOOP_OFF;
                    }
                    config->explicit_mask |= CFG_EXPLICIT_LOOP;
                }
                else if (yia_strcasecmp(key, "visual_style") == 0)
                {
                    if (yia_strcasecmp(value, "bars") == 0)
                    {
                        config->visual_style = APP_VISUAL_BARS;
                    }
                    else if (yia_strcasecmp(value, "comet") == 0 || yia_strcasecmp(value, "mirror") == 0)
                    {
                        config->visual_style = APP_VISUAL_COMET;
                    }
                    else if (yia_strcasecmp(value, "waveform") == 0)
                    {
                        config->visual_style = APP_VISUAL_WAVEFORM;
                    }
                    else if (yia_strcasecmp(value, "circular") == 0)
                    {
                        config->visual_style = APP_VISUAL_CIRCULAR;
                    }
                    config->explicit_mask |= CFG_EXPLICIT_VISUAL;
                }
                else if (yia_strcasecmp(key, "stars") == 0 || yia_strcasecmp(key, "stars_enabled") == 0)
                {
                    config->stars_enabled = SDL_atoi(value) != 0;
                }
                else if (yia_strcasecmp(key, "stars_density") == 0)
                {
                    config->stars_density = SDL_clamp((float)SDL_atof(value), 0.0f, 1.0f);
                }
                else if (yia_strcasecmp(key, "stars_twinkle") == 0)
                {
                    config->stars_twinkle = SDL_clamp((float)SDL_atof(value), 0.0f, 1.0f);
                }
                else if (yia_strcasecmp(key, "stars_speed") == 0)
                {
                    config->stars_speed = SDL_clamp((float)SDL_atof(value), 0.0f, 3.0f);
                }
                else if (yia_strcasecmp(key, "stars_brightness") == 0)
                {
                    config->stars_brightness = SDL_clamp((float)SDL_atof(value), 0.0f, 2.0f);
                }
                else if (yia_strcasecmp(key, "stars_meteor") == 0)
                {
                    config->stars_meteor = SDL_clamp((float)SDL_atof(value), 0.0f, 1.0f);
                }
                else if (yia_strcasecmp(key, "stars_nebula") == 0)
                {
                    config->stars_nebula = SDL_clamp((float)SDL_atof(value), 0.0f, 1.0f);
                }
                else if (yia_strcasecmp(key, "font_size_title") == 0)
                {
                    config->font_size_title = SDL_clamp(SDL_atoi(value), 12, 48);
                }
                else if (yia_strcasecmp(key, "font_size_info") == 0)
                {
                    config->font_size_info = SDL_clamp(SDL_atoi(value), 10, 32);
                }
                else if (yia_strcasecmp(key, "font_size_toast") == 0)
                {
                    config->font_size_toast = SDL_clamp(SDL_atoi(value), 10, 32);
                }
                else if (yia_strcasecmp(key, "font_size_list") == 0)
                {
                    config->font_size_list = SDL_clamp(SDL_atoi(value), 10, 32);
                }
                else if (yia_strcasecmp(key, "font_path") == 0)
                {
                    yia_strlcpy(config->font_path, value, sizeof(config->font_path));
                }
                else if (yia_strcasecmp(key, "music_dir") == 0)
                {
                    yia_strlcpy(config->music_dir, value, sizeof(config->music_dir));
                }
                else if (yia_strcasecmp(key, "eq_enable") == 0 || yia_strcasecmp(key, "eq_enabled") == 0)
                {
                    config->eq_enabled = SDL_atoi(value) != 0;
                }
                else if (yia_strcasecmp(key, "eq_preamp") == 0)
                {
                    config->eq_preamp = SDL_clamp((float)SDL_atof(value), -12.0f, 12.0f);
                }
                else if (yia_strncasecmp(key, "eq_", 3) == 0)
                {
                    /* eq_0 .. eq_9：各段增益（-12..+12 dB） */
                    int band = SDL_atoi(key + 3);
                    if (band >= 0 && band < 10)
                    {
                        config->eq_gain[band] = SDL_clamp((float)SDL_atof(value), -12.0f, 12.0f);
                    }
                }
            }
        }

        line = next;
    }

    yia_free_platform(buffer);
    LOG_INFO("config: 已加载 %s", path);

    return 0;
}

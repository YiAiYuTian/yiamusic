/* 轻量单元测试（CTest）：纯逻辑模块，不依赖窗口/音频设备 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "audio/lyrics.h"
#include "app/theme.h"
#include "config/config.h"
#include "config/settings.h"
#include "utils/memory.h"
#include "utils/utils.h"

static int g_failures;
static int g_checks;

#define CHECK(cond)                                                             \
    do {                                                                        \
        g_checks++;                                                             \
        if (!(cond)) {                                                          \
            fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);     \
            g_failures++;                                                       \
        }                                                                       \
    } while (0)

#define CHECK_STR(actual, expected)                                             \
    do {                                                                        \
        g_checks++;                                                             \
        const char* a_ = (actual);                                              \
        const char* e_ = (expected);                                            \
        if (a_ == NULL || strcmp(a_, e_) != 0) {                                \
            fprintf(stderr, "FAIL %s:%d  '%s' != '%s'\n", __FILE__, __LINE__,   \
                    a_ != NULL ? a_ : "(null)", e_);                            \
            g_failures++;                                                       \
        }                                                                       \
    } while (0)

#define CHECK_NEAR(actual, expected, eps)                                       \
    do {                                                                        \
        g_checks++;                                                             \
        double a_ = (actual);                                                   \
        double e_ = (expected);                                                 \
        if (fabs(a_ - e_) > (eps)) {                                            \
            fprintf(stderr, "FAIL %s:%d  %.6f != %.6f\n", __FILE__, __LINE__,   \
                    a_, e_);                                                    \
            g_failures++;                                                       \
        }                                                                       \
    } while (0)

static void write_file(const char* path, const char* text)
{
    FILE* file = fopen(path, "wb");
    if (file == NULL)
    {
        fprintf(stderr, "cannot write %s\n", path);
        return;
    }
    fwrite(text, 1, strlen(text), file);
    fclose(file);
}

static void test_time_and_utf8(void)
{
    char buffer[32];

    utils_format_time(0.0, buffer, (int)sizeof(buffer));
    CHECK_STR(buffer, "0:00");
    utils_format_time(65.4, buffer, (int)sizeof(buffer));
    CHECK_STR(buffer, "1:05");
    utils_format_time(3661.0, buffer, (int)sizeof(buffer));
    CHECK_STR(buffer, "1:01:01");

    CHECK(utils_utf8_valid("中文 abc"));
    CHECK(utils_utf8_length("中文abc") == 5);
    CHECK(!utils_utf8_valid("\xC3\x28"));

    char name[64];
    utils_basename_no_ext("a/b/Tank - 千年泪.flac", name, (int)sizeof(name));
    CHECK_STR(name, "Tank - 千年泪");
    utils_basename_no_ext("C:\\music\\song.MP3", name, (int)sizeof(name));
    CHECK_STR(name, "song");

    CHECK(utils_path_is_audio("x.MP3"));
    CHECK(!utils_path_is_audio("x.txt"));
    CHECK(utils_path_is_cue("x.CUE"));
    CHECK(utils_path_is_m3u8("x.m3u8"));
    CHECK(utils_is_url("https://example.com/a.mp3"));
    CHECK(!utils_is_url("C:\\a.mp3"));
}

static void test_cue_parse(void)
{
    const char* path = "yia_test_sheet.cue";
    write_file(path,
               "FILE \"album.flac\" WAVE\n"
               "  TRACK 01 AUDIO\n"
               "    TITLE \"Song A\"\n"
               "    PERFORMER \"Artist\"\n"
               "    INDEX 01 00:00:00\n"
               "  TRACK 02 AUDIO\n"
               "    TITLE \"Song B\"\n"
               "    INDEX 01 03:20:37\n");

    struct cue_track* tracks = NULL;
    int count = 0;
    int ok = utils_cue_parse(path, &tracks, &count);
    CHECK(ok == 0);
    CHECK(count == 2);
    if (tracks != NULL && count == 2)
    {
        CHECK_STR(tracks[0].file, "album.flac");
        CHECK_STR(tracks[0].title, "Song A");
        CHECK_STR(tracks[0].performer, "Artist");
        CHECK_NEAR(tracks[0].offset, 0.0, 0.001);
        CHECK_STR(tracks[1].title, "Song B");
        CHECK_NEAR(tracks[1].offset, 200.0 + 37.0 / 75.0, 0.01);
    }
    yia_free(tracks);
    remove(path);
}

static void test_config_ini(void)
{
    const char* path = "yia_test_config.ini";
    write_file(path,
               "[visual]\n"
               "theme = midnight\n"
               "lang = en\n"
               "visual_style = waveform\n"
               "[window]\n"
               "window_width = 1600\n"
               "window_height = 900\n"
               "window_x = 40\n"
               "window_y = 60\n"
               "[audio]\n"
               "default_volume = 0.35\n"
               "stars = 0\n"
               "stars_density = 1.8\n"
               "stars_speed = 5.0\n"
               "stars_brightness = -3.0\n"
               "stars_meteor = 2.0\n"
               "stars_nebula = 0.5\n"
               "desktop_lyrics_size = 80\n"
               "desktop_lyrics_opacity = 0.05\n"
               "[files]\n"
               "music_dir = D:/music\n");

    struct app_config config;
    config_set_defaults(&config);
    CHECK(config_load_file(&config, path) == 0);
    CHECK(config.theme == 1);
    CHECK(config.lang == 1);
    CHECK(config.visual_style == APP_VISUAL_WAVEFORM);
    CHECK(config.window_width == 1600);
    CHECK(config.window_height == 900);
    CHECK(config.window_x == 40);
    CHECK(config.window_y == 60);
    CHECK_NEAR(config.default_volume, 0.35, 0.0001);
    CHECK_STR(config.music_dir, "D:/music");
    CHECK((config.explicit_mask & CFG_EXPLICIT_THEME) != 0u);
    CHECK((config.explicit_mask & CFG_EXPLICIT_WINDOW_SIZE) != 0u);

    /* 星空参数：0/1 开关 + 各范围 clamp */
    CHECK(config.stars_enabled == 0);
    CHECK_NEAR(config.stars_density, 1.0, 0.0001);    /* 1.8 -> 1.0 */
    CHECK_NEAR(config.stars_speed, 3.0, 0.0001);      /* 5.0 -> 3.0 */
    CHECK_NEAR(config.stars_brightness, 0.0, 0.0001); /* -3.0 -> 0.0 */
    CHECK_NEAR(config.stars_meteor, 1.0, 0.0001);     /* 2.0 -> 1.0 */
    CHECK_NEAR(config.stars_nebula, 0.5, 0.0001);
    CHECK_NEAR(config.desktop_lyrics_size, 48.0, 0.0001);   /* 80 -> 48 */
    CHECK_NEAR(config.desktop_lyrics_opacity, 0.2, 0.0001); /* 0.05 -> 0.2 */

    struct app_config defaults;
    config_set_defaults(&defaults);
    CHECK_NEAR(defaults.desktop_lyrics_size, 30.0, 0.0001);
    CHECK_NEAR(defaults.desktop_lyrics_opacity, 0.55, 0.0001);
    CHECK(defaults.stars_enabled == 1);
    CHECK_NEAR(defaults.stars_density, 0.2, 0.0001);
    CHECK_NEAR(defaults.stars_twinkle, 0.85, 0.0001);
    CHECK_NEAR(defaults.stars_speed, 1.0, 0.0001);
    CHECK_NEAR(defaults.stars_brightness, 1.0, 0.0001);
    CHECK_NEAR(defaults.stars_meteor, 0.35, 0.0001);
    CHECK_NEAR(defaults.stars_nebula, 0.25, 0.0001);

    CHECK(config.theme != defaults.theme);   /* warm(0) -> midnight(1) */
    remove(path);
}

static void test_theme_parse(void)
{
    const char* path = "yia_test_theme.ini";
    const char* names[6] = { "warm", "ink", "celadon", "dusk", "plum", "paper" };
    for (int i = 0; i < 6; i++)
    {
        char ini[64];
        snprintf(ini, sizeof(ini), "[visual]\ntheme = %s\n", names[i]);
        write_file(path, ini);
        struct app_config config;
        config_set_defaults(&config);
        CHECK(config_load_file(&config, path) == 0);
        CHECK(config.theme == i);
    }
    write_file(path, "[visual]\ntheme = midnight\n");
    struct app_config alias;
    config_set_defaults(&alias);
    CHECK(config_load_file(&alias, path) == 0);
    CHECK(alias.theme == 1);   /* 旧名 midnight -> ink */

    write_file(path, "[visual]\ntheme = sakura\n");
    config_set_defaults(&alias);
    CHECK(config_load_file(&alias, path) == 0);
    CHECK(alias.theme == 4);   /* 旧名 sakura -> plum */

    write_file(path, "[visual]\ntheme = unknown-theme\n");
    struct app_config config;
    config_set_defaults(&config);
    CHECK(config_load_file(&config, path) == 0);
    CHECK(config.theme == 0);   /* 未知主题回落到 warm */
    remove(path);
}

/* 主题可读性：正文需 AA(4.5:1)，次要文字/强调色至少 3:1 */
static double srgb_to_linear(double c)
{
    return (c <= 0.03928) ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

static double color_luminance(const float* rgb)
{
    return 0.2126 * srgb_to_linear((double)rgb[0]) +
           0.7152 * srgb_to_linear((double)rgb[1]) +
           0.0722 * srgb_to_linear((double)rgb[2]);
}

static double contrast_ratio(const float* fg, const float* bg)
{
    double a = color_luminance(fg);
    double b = color_luminance(bg);
    if (a < b)
    {
        double t = a;
        a = b;
        b = t;
    }
    return (a + 0.05) / (b + 0.05);
}

static void test_theme_contrast(void)
{
    CHECK(theme_count() == 6);
    CHECK(theme_is_light(5) == 1);
    CHECK(theme_is_light(1) == 1);
    CHECK(theme_is_light(2) == 1);
    CHECK(theme_is_light(4) == 1);
    CHECK(theme_is_light(0) == 0);
    CHECK(theme_is_light(3) == 1);
    for (int i = 0; i < theme_count(); i++)
    {
        theme_set(i);
        const float* bg = theme_get_color(YIA_COLOR_BG);
        const float* text = theme_get_color(YIA_COLOR_TEXT);
        const float* dim = theme_get_color(YIA_COLOR_DIM);
        const float* accent = theme_get_color(YIA_COLOR_ACCENT);
        const float* accent2 = theme_get_color(YIA_COLOR_ACCENT_2);
        const float* warn = theme_get_color(YIA_COLOR_WARN);
        CHECK(contrast_ratio(text, bg) >= 4.5);
        CHECK(contrast_ratio(dim, bg) >= 3.0);
        CHECK(contrast_ratio(accent, bg) >= 3.0);
        CHECK(contrast_ratio(accent2, bg) >= 3.0);
        CHECK(contrast_ratio(warn, bg) >= 3.0);
    }
    theme_set(0);
}

static void test_settings_roundtrip(void)
{
    const char* path = "yia_test.settings";

    struct app_settings saved;
    settings_init(&saved);
    saved.has_theme = 1;
    saved.theme = 1;
    saved.has_volume = 1;
    saved.volume = 0.42f;
    saved.has_window_pos = 1;
    saved.window_x = 100;
    saved.window_y = 120;
    saved.has_window_size = 1;
    saved.window_width = 1280;
    saved.window_height = 800;
    CHECK(settings_save(&saved, path) == 0);

    struct app_settings loaded;
    settings_init(&loaded);
    CHECK(settings_load(&loaded, path) == 0);
    CHECK(loaded.has_theme == 1 && loaded.theme == 1);
    CHECK_NEAR(loaded.volume, 0.42, 0.0001);
    CHECK(loaded.window_x == 100 && loaded.window_y == 120);
    CHECK(loaded.window_width == 1280 && loaded.window_height == 800);

    /* 优先级：ini 显式键 > settings */
    struct app_config config;
    config_set_defaults(&config);
    config.explicit_mask = 0u;
    settings_apply(&loaded, &config);
    CHECK(config.theme == 1);

    config_set_defaults(&config);
    config.theme = 0;
    config.explicit_mask = CFG_EXPLICIT_THEME;
    settings_apply(&loaded, &config);
    CHECK(config.theme == 0);

    remove(path);
}

static void test_lyrics_parse(void)
{
    const char* lrc = "yia_test_song.lrc";
    write_file(lrc,
               "[ti:Test]\n"
               "[00:01.00]line one\n"
               "[00:03.50]line two\n"
               "[00:05.25][00:07.00]repeat\n");

    struct lyrics* lyrics = lyrics_load("yia_test_song.flac");
    CHECK(lyrics != NULL);
    if (lyrics != NULL)
    {
        CHECK(lyrics_line_count(lyrics) == 4);
        CHECK_NEAR(lyrics_line_time(lyrics, 0), 1.0, 0.001);
        CHECK_STR(lyrics_line_text(lyrics, 0), "line one");
        CHECK_STR(lyrics_line_text(lyrics, 1), "line two");
        CHECK_STR(lyrics_line_text(lyrics, 2), "repeat");
        CHECK_NEAR(lyrics_line_time(lyrics, 3), 7.0, 0.001);
        CHECK(lyrics_find_line(lyrics, 4.0) == 1);
        CHECK(lyrics_find_line(lyrics, 0.5) == -1);
        lyrics_destroy(lyrics);
    }
    remove(lrc);
}

int main(void)
{
    test_time_and_utf8();
    test_cue_parse();
    test_config_ini();
    test_theme_parse();
    test_theme_contrast();
    test_settings_roundtrip();
    test_lyrics_parse();

    if (g_failures == 0)
    {
        printf("yia_tests: %d checks passed\n", g_checks);
        return 0;
    }
    fprintf(stderr, "yia_tests: %d/%d checks failed\n", g_failures, g_checks);
    return 1;
}

/* 轻量单元测试（CTest）：纯逻辑模块，不依赖窗口/音频设备 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include <SDL3/SDL.h>

#include "audio/lyrics.h"
#include "utils/hash.h"
#include "utils/array.h"
#include "app/theme.h"
#include "config/config.h"
#include "config/settings.h"
#include "utils/memory.h"
#include "utils/utils.h"
#include "yia_ui.h"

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

    struct cue_track_s* tracks = NULL;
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
               "theme = midnight          # inline comment\n"
               "lang = en                  # inline comment\n"
               "visual_style = waveform    # inline comment\n"
               "[window]\n"
               "window_width = 1600\n"
               "window_height = 900\n"
               "window_x = 40\n"
               "window_y = 60\n"
               "[playback]\n"
               "loop_mode = one           # inline comment\n"
               "[audio]\n"
               "default_volume = 0.35\n"
               "stars = 0\n"
               "stars_density = 1.8\n"
               "stars_speed = 5.0\n"
               "stars_brightness = -3.0\n"
               "stars_meteor = 2.0\n"
               "stars_nebula = 0.5\n"
               "[files]\n"
               "music_dir = D:/music       # inline comment\n");

    struct app_config_s config;
    config_set_defaults(&config);
    CHECK(config_load_file(&config, path) == 0);
    CHECK(config.theme == 1);
    CHECK(config.lang == 1);
    CHECK(config.visual_style == APP_VISUAL_WAVEFORM);
    CHECK(config.loop_mode == APP_LOOP_ONE);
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

    struct app_config_s defaults;
    config_set_defaults(&defaults);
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
        struct app_config_s config;
        config_set_defaults(&config);
        CHECK(config_load_file(&config, path) == 0);
        CHECK(config.theme == i);
    }
    write_file(path, "[visual]\ntheme = midnight\n");
    struct app_config_s alias;
    config_set_defaults(&alias);
    CHECK(config_load_file(&alias, path) == 0);
    CHECK(alias.theme == 1);   /* 旧名 midnight -> ink */

    write_file(path, "[visual]\ntheme = sakura\n");
    config_set_defaults(&alias);
    CHECK(config_load_file(&alias, path) == 0);
    CHECK(alias.theme == 4);   /* 旧名 sakura -> plum */

    write_file(path, "[visual]\ntheme = unknown-theme\n");
    struct app_config_s config;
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

    struct app_settings_s saved;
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

    struct app_settings_s loaded;
    settings_init(&loaded);
    CHECK(settings_load(&loaded, path) == 0);
    CHECK(loaded.has_theme == 1 && loaded.theme == 1);
    CHECK_NEAR(loaded.volume, 0.42, 0.0001);
    CHECK(loaded.window_x == 100 && loaded.window_y == 120);
    CHECK(loaded.window_width == 1280 && loaded.window_height == 800);

    /* 优先级：ini 显式键 > settings */
    struct app_config_s config;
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
               "[00:05.25][00:07.00]repeat\n"
               "[00:09.00]<00:09.00>你<00:09.40>好\n");

    struct lyrics_s* lyrics = lyrics_load("yia_test_song.flac");
    CHECK(lyrics != NULL);
    if (lyrics != NULL)
    {
        CHECK(lyrics_line_count(lyrics) == 5);
        CHECK_NEAR(lyrics_line_time(lyrics, 0), 1.0, 0.001);
        CHECK_STR(lyrics_line_text(lyrics, 0), "line one");
        CHECK_STR(lyrics_line_text(lyrics, 1), "line two");
        CHECK_STR(lyrics_line_text(lyrics, 2), "repeat");
        CHECK_NEAR(lyrics_line_time(lyrics, 3), 7.0, 0.001);
        CHECK_STR(lyrics_line_text(lyrics, 4), "你好");
        CHECK(lyrics_word_count(lyrics, 4) == 2);
        CHECK_NEAR(lyrics_word_time(lyrics, 4, 0), 9.0, 0.001);
        CHECK_NEAR(lyrics_word_time(lyrics, 4, 1), 9.4, 0.001);
        CHECK_STR(lyrics_word_text(lyrics, 4, 0), "你");
        CHECK_STR(lyrics_word_text(lyrics, 4, 1), "好");
        CHECK(lyrics_find_line(lyrics, 4.0) == 1);
        CHECK(lyrics_find_line(lyrics, 0.5) == -1);
        lyrics_destroy(lyrics);
    }
    remove(lrc);
}

static void test_utils_containers(void)
{
    yia_strmap_t* sm = yia_strmap_create(4);
    CHECK(sm != NULL);
    if (sm != NULL)
    {
        for (int i = 0; i < 200; i++)
        {
            char key[32];
            snprintf(key, sizeof(key), "key-%d", i);
            CHECK(yia_strmap_put(sm, key, (void*)(intptr_t)(i + 1)) == 1);
        }
        CHECK(yia_strmap_count(sm) == 200);
        CHECK((intptr_t)yia_strmap_get(sm, "key-77") == 78);
        CHECK(yia_strmap_remove(sm, "key-77") == 1);
        CHECK(yia_strmap_get(sm, "key-77") == NULL);
        CHECK(yia_strmap_count(sm) == 199);
        yia_strmap_destroy(sm);
    }

    yia_u64map_t* um = yia_u64map_create(4);
    CHECK(um != NULL);
    if (um != NULL)
    {
        for (uint64_t i = 0; i < 500; i++)
        {
            CHECK(yia_u64map_put(um, i * 17 + 3, (void*)(uintptr_t)(i + 1)) == 1);
        }
        CHECK(yia_u64map_count(um) == 500);
        CHECK((uintptr_t)yia_u64map_get(um, 77 * 17 + 3) == 78);
        CHECK(yia_u64map_remove(um, 77 * 17 + 3) == 1);
        CHECK(yia_u64map_get(um, 77 * 17 + 3) == NULL);
        yia_u64map_destroy(um);
    }

    yia_array_t arr;
    CHECK(yia_array_init(&arr, sizeof(int)) == 0);
    for (int i = 0; i < 1000; i++)
    {
        int* value = (int*)yia_array_push(&arr);
        CHECK(value != NULL);
        if (value != NULL)
        {
            *value = i;
        }
    }
    CHECK(yia_array_count(&arr) == 1000);
    CHECK(*(int*)yia_array_at(&arr, 999) == 999);
    yia_array_clear(&arr);
    CHECK(yia_array_count(&arr) == 0);
    yia_array_free(&arr);
}

static void test_utils_scan(void)
{
    const char* dir = "yia_scan_test";
    SDL_CreateDirectory(dir);
    write_file("yia_scan_test/a.mp3", "");

    char** paths = NULL;
    int count = 0;
    CHECK(utils_scan_path(dir, &paths, &count) == 1);
    CHECK(count == 1);
    CHECK(utils_scan_path(dir, &paths, &count) == 0);
    CHECK(count == 1);
    utils_free_path_list(paths, count);

    SDL_RemovePath("yia_scan_test/a.mp3");
    SDL_RemovePath(dir);
}

/* ---------- UI 节点库（yia_ui.h） ---------- */

static float g_ui_test_layer = -1.0f;
static int g_ui_test_clicked;

static void* ui_test_alloc(void* host, size_t size) { (void)host; return malloc(size); }
static void ui_test_free(void* host, void* ptr) { (void)host; free(ptr); }
static void ui_test_text(void* h, float x, float y, const char* t, float s, const float c[4])
{ (void)h; (void)x; (void)y; (void)t; (void)s; (void)c; }
static void ui_test_round(void* h, float x, float y, float w, float ht, float r, const float c[4])
{ (void)h; (void)x; (void)y; (void)w; (void)ht; (void)r; (void)c; }
static void ui_test_round_outline(void* h, float x, float y, float w, float ht, float r, float t, const float c[4])
{ (void)h; (void)x; (void)y; (void)w; (void)ht; (void)r; (void)t; (void)c; }
static void ui_test_texture(void* h, void* tex, float x, float y, float w, float ht, float a)
{ (void)h; (void)tex; (void)x; (void)y; (void)w; (void)ht; (void)a; }
static float ui_test_measure(void* h, const char* t, float s)
{ (void)h; (void)t; (void)s; return 0.0f; }
static void ui_test_mouse(void* h, float* x, float* y, int* inside)
{ (void)h; if (x) *x = 0.0f; if (y) *y = 0.0f; if (inside) *inside = 0; }
static void ui_test_layer(void* h, float z) { (void)h; g_ui_test_layer = z; }
static void ui_test_alpha(void* h, float a) { (void)h; (void)a; }
static void ui_test_offset(void* h, float dx, float dy) { (void)h; (void)dx; (void)dy; }
static void ui_test_scale(void* h, float s) { (void)h; (void)s; }
static void ui_test_click_cb(yia_ui_context_t* ctx, yia_ui_node_t* node, void* user)
{ (void)ctx; (void)node; (void)user; g_ui_test_clicked = 1; }

static void test_ui_nodes(void)
{
    yia_host_api_t api;
    memset(&api, 0, sizeof(api));
    api.alloc = ui_test_alloc;
    api.free_fn = ui_test_free;
    api.draw_text = ui_test_text;
    api.draw_rounded_rect = ui_test_round;
    api.draw_rounded_rect_outline = ui_test_round_outline;
    api.draw_texture = ui_test_texture;
    api.measure_text = ui_test_measure;
    api.get_mouse_state = ui_test_mouse;
    api.set_layer = ui_test_layer;
    api.set_ui_alpha = ui_test_alpha;
    api.set_ui_offset = ui_test_offset;
    api.set_ui_scale = ui_test_scale;

    yia_ui_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.api = &api;

    yia_ui_custom_desc_t root_desc;
    memset(&root_desc, 0, sizeof(root_desc));
    root_desc.base.size = (uint32_t)sizeof(root_desc);
    root_desc.base.version = YIA_UI_DESC_VERSION;
    root_desc.base.type = YIA_UI_CUSTOM;
    yia_ui_node_t* root = yia_ui_create(&ctx, &root_desc.base);
    CHECK(root != NULL);

    float color[4] = { 1.0f, 1.0f, 1.0f, 1.0f };

    yia_ui_panel_desc_t p1;
    memset(&p1, 0, sizeof(p1));
    p1.base.size = (uint32_t)sizeof(p1);
    p1.base.version = YIA_UI_DESC_VERSION;
    p1.base.type = YIA_UI_PANEL;
    p1.base.z = 100;
    p1.base.w = 100.0f; p1.base.h = 100.0f;
    memcpy(p1.color, color, sizeof(p1.color));

    yia_ui_panel_desc_t p2 = p1;
    p2.base.z = 700;

    yia_ui_button_desc_t b1;
    memset(&b1, 0, sizeof(b1));
    b1.base.size = (uint32_t)sizeof(b1);
    b1.base.version = YIA_UI_DESC_VERSION;
    b1.base.type = YIA_UI_BUTTON;
    b1.base.z = 800;
    b1.base.x = 10.0f; b1.base.y = 10.0f;
    b1.base.w = 80.0f; b1.base.h = 30.0f;
    b1.text = "ok"; b1.size = 12.0f; b1.radius = 4.0f;
    memcpy(b1.color, color, sizeof(b1.color));
    memcpy(b1.hover, color, sizeof(b1.hover));
    memcpy(b1.text_color, color, sizeof(b1.text_color));
    b1.on_click = ui_test_click_cb;

    yia_ui_button_desc_t b2 = b1;
    b2.base.z = 810;
    b2.base.y = 50.0f;
    b2.text = "two";

    yia_ui_node_t* low = yia_ui_create(&ctx, &p1.base);
    yia_ui_node_t* high = yia_ui_create(&ctx, &p2.base);
    yia_ui_node_t* btn = yia_ui_create(&ctx, &b1.base);
    yia_ui_node_t* btn2 = yia_ui_create(&ctx, &b2.base);
    CHECK(low != NULL && high != NULL && btn != NULL && btn2 != NULL);
    yia_ui_add_child(root, low);
    yia_ui_add_child(root, high);
    yia_ui_add_child(root, btn);
    yia_ui_add_child(root, btn2);

    CHECK(yia_ui_hit(root, 20.0f, 20.0f) == btn);

    g_ui_test_clicked = 0;
    CHECK(yia_ui_pointer(&ctx, root, 20.0f, 20.0f, 1, 0) == 1);
    CHECK(yia_ui_pointer(&ctx, root, 20.0f, 20.0f, 0, 1) == 1);
    CHECK(g_ui_test_clicked == 1);

    yia_ui_set_disabled(btn, 1);
    g_ui_test_clicked = 0;
    yia_ui_pointer(&ctx, root, 20.0f, 20.0f, 1, 0);
    yia_ui_pointer(&ctx, root, 20.0f, 20.0f, 0, 1);
    CHECK(g_ui_test_clicked == 0);
    yia_ui_set_disabled(btn, 0);

    ctx.focused = btn;
    CHECK(yia_ui_focus_next(&ctx, root, 1) == btn2);
    CHECK(yia_ui_focus_next(&ctx, root, -1) == btn);

    yia_ui_animate(&ctx, high, YIA_UI_PROP_SCALE, 0.5f, 1.0f, 0.0f, YIA_UI_EASE_LINEAR);
    yia_ui_update(&ctx, root, 0.5f);
    CHECK(fabsf(high->scale - 0.75f) < 0.01f);

    yia_ui_draw(&ctx, root);
    CHECK(g_ui_test_layer >= 0.79f && g_ui_test_layer <= 0.81f);

    yia_ui_destroy(&ctx, root);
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
    test_utils_containers();
    test_utils_scan();
    test_ui_nodes();

    if (g_failures == 0)
    {
        printf("yia_tests: %d checks passed\n", g_checks);
        return 0;
    }
    fprintf(stderr, "yia_tests: %d/%d checks failed\n", g_failures, g_checks);
    return 1;
}

#include "ui_backdrop.h"

#include "ui_draw.h"
#include "ui_theme.h"
#include <math.h>

static const yia_host_api_t* api = NULL;
static void* host = NULL;
static const ui_layout_t* g_backdrop_layout = NULL;
static double g_backdrop_time = 0.0;

/* 主题背景特效：low-alpha 水墨/青瓷/暮山/梅影，绘制在 visual 之下 */
static void backdrop_ink(float w, float h, float s)
{
    float c[4];
    for (int i = 0; i < 9; i++)
    {
        float cx = -70.0f * s + (float)i * 38.0f * s + sinf((float)i * 1.3f) * 26.0f * s
                   + sinf((float)g_backdrop_time * 0.12f + (float)i) * 10.0f * s;
        float cy = -50.0f * s + (float)i * 20.0f * s;
        ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.018f, c);
        api->draw_circle(host, cx, cy, (150.0f - (float)i * 8.0f) * s, c);
    }
    for (int i = 0; i < 6; i++)
    {
        float cx = w + 40.0f * s - (float)i * 30.0f * s;
        float cy = h - 30.0f * s - (float)i * 22.0f * s;
        ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.014f, c);
        api->draw_circle(host, cx, cy, (120.0f + (float)i * 6.0f) * s, c);
    }
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.035f, c);
    api->draw_line(host, w * 0.52f, h * 0.18f, w * 0.92f, h * 0.30f, 22.0f * s, c);
    api->draw_line(host, w * 0.60f, h * 0.22f, w * 0.96f, h * 0.36f, 7.0f * s, c);
    api->draw_line(host, w * 0.70f, h * 0.12f, w * 0.98f, h * 0.20f, 3.0f * s, c);
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.16f, c);
    api->draw_rounded_rect(host, w - 78.0f * s, h - 96.0f * s, 34.0f * s, 34.0f * s, 4.0f * s, c);
}

static void backdrop_celadon(float w, float h, float s)
{
    float c[4];
    for (int i = 0; i < 5; i++)
    {
        ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.025f, c);
        api->draw_ring_arc(host, w - 40.0f * s, h - 30.0f * s,
                            (90.0f + (float)i * 46.0f + sinf((float)g_backdrop_time * 0.20f + (float)i) * 3.0f) * s,
                            (96.0f + (float)i * 46.0f + sinf((float)g_backdrop_time * 0.20f + (float)i) * 3.0f) * s,
                            0.0f, 360.0f, c);
    }
    for (int i = 0; i < 14; i++)
    {
        float t = (float)i / 14.0f;
        float x0 = w * (0.06f + t * 0.35f);
        float y0 = h * (0.78f + sinf(t * 6.0f) * 0.05f);
        float x1 = x0 + (34.0f + (float)(i % 4) * 18.0f) * s;
        float y1 = y0 - (28.0f + (float)(i % 5) * 12.0f) * s;
        ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT_2, 0.035f, c);
        api->draw_line(host, x0, y0, x1, y1, 1.0f * s, c);
    }
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.018f, c);
    api->draw_gradient_quad(host, 0.0f, h * 0.62f, w, h * 0.38f, c, c);
}

static void backdrop_dusk(float w, float h, float s)
{
    float c[4];
    for (int i = 0; i < 4; i++)
    {
        ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.018f, c);
        api->draw_circle(host, w * 0.78f, h * 0.34f,
                         (170.0f + (float)i * 26.0f + sinf((float)g_backdrop_time * 0.25f) * 8.0f) * s, c);
    }
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT_2, 0.055f, c);
    api->draw_triangle(host, 0.0f, h, w * 0.20f, h * 0.76f, w * 0.42f, h, c);
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT_2, 0.040f, c);
    api->draw_triangle(host, w * 0.22f, h, w * 0.48f, h * 0.72f, w * 0.75f, h, c);
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT_2, 0.030f, c);
    api->draw_triangle(host, w * 0.55f, h, w * 0.80f, h * 0.80f, w, h, c);
}

static void backdrop_plum(float w, float h, float s)
{
    float c[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT_2, 0.06f, c);
    api->draw_line(host, w, h * 0.80f, w * 0.68f, h * 0.48f, 7.0f * s, c);
    api->draw_line(host, w * 0.68f, h * 0.48f, w * 0.45f, h * 0.34f, 5.0f * s, c);
    api->draw_line(host, w * 0.68f, h * 0.48f, w * 0.60f, h * 0.20f, 4.0f * s, c);
    api->draw_line(host, w * 0.45f, h * 0.34f, w * 0.30f, h * 0.28f, 3.0f * s, c);
    for (int i = 0; i < 7; i++)
    {
        float bx = w * (0.30f + 0.06f * (float)(i % 3)) + (float)i * 12.0f * s
                   + sinf((float)g_backdrop_time * 0.30f + (float)i) * 6.0f * s;
        float by = h * (0.26f + 0.04f * (float)(i % 4))
                   + cosf((float)g_backdrop_time * 0.22f + (float)i) * 4.0f * s;
        ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.10f, c);
        for (int p = 0; p < 5; p++)
        {
            float a = (float)p * 6.2831853f / 5.0f;
            api->draw_circle(host, bx + cosf(a) * 5.0f * s, by + sinf(a) * 5.0f * s,
                             3.0f * s, c);
        }
    }
}

void ui_backdrop_draw(const yia_host_api_t* host_api, void* host_ptr,
                      const ui_layout_t* layout, double time_seconds)
{
    api = host_api;
    host = host_ptr;
    g_backdrop_layout = layout;
    g_backdrop_time = time_seconds;
    int t = api->get_theme(host);
    if (t < 1 || t > 4 || layout == NULL) return;
    float w = (float)layout->width;
    float h = (float)layout->height;
    float s = layout->scale;
    switch (t)
    {
    case 1: backdrop_ink(w, h, s); break;
    case 2: backdrop_celadon(w, h, s); break;
    case 3: backdrop_dusk(w, h, s); break;
    case 4: backdrop_plum(w, h, s); break;
    default: break;
    }
}

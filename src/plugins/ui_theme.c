#include "ui_theme.h"

#include <string.h>

#define THEME_FADE_SECONDS 0.28f

static float g_display[YIA_THEME_COLOR_COUNT][4];
static float g_from[YIA_THEME_COLOR_COUNT][4];
static int g_primed;
static int g_transitioning;
static float g_blend = 1.0f;

static float clamp01(float v)
{
    if (v < 0.0f)
    {
        return 0.0f;
    }
    if (v > 1.0f)
    {
        return 1.0f;
    }
    return v;
}

void ui_theme_begin_transition(void)
{
    if (!g_primed)
    {
        g_transitioning = 0;
        g_blend = 1.0f;
        return;
    }
    memcpy(g_from, g_display, sizeof(g_from));
    g_transitioning = 1;
    g_blend = 0.0f;
}

void ui_theme_advance(float dt)
{
    if (!g_transitioning)
    {
        return;
    }
    if (dt < 0.0f)
    {
        dt = 0.0f;
    }
    g_blend += dt / THEME_FADE_SECONDS;
    if (g_blend >= 1.0f)
    {
        g_blend = 1.0f;
        g_transitioning = 0;
    }
}

/* 取一个槽位当前显示色（过渡期间在旧色与新主题色之间插值） */
static void theme_slot_color(const yia_host_api_t* api, void* host, int slot, float out[4])
{
    const float* target = api->get_theme_color(host, slot);
    if (!g_primed)
    {
        memcpy(g_display, target, sizeof(float) * 4);
        g_primed = 1;
    }
    if (g_transitioning)
    {
        float t = g_blend * g_blend * (3.0f - 2.0f * g_blend);   /* smoothstep */
        for (int i = 0; i < 4; i++)
        {
            out[i] = g_from[slot][i] + (target[i] - g_from[slot][i]) * t;
        }
    }
    else
    {
        for (int i = 0; i < 4; i++)
        {
            out[i] = target[i];
        }
    }
    memcpy(g_display[slot], out, sizeof(float) * 4);
}

void ui_theme_color(const yia_host_api_t* api, void* host, int slot, float alpha, float out[4])
{
    float color[4];
    theme_slot_color(api, host, slot, color);
    out[0] = color[0];
    out[1] = color[1];
    out[2] = color[2];
    out[3] = color[3] * alpha;
}

void ui_theme_ramp(const yia_host_api_t* api, void* host, float t, float alpha, float out[4])
{
    float a[4];
    float b[4];
    theme_slot_color(api, host, YIA_THEME_COLOR_ACCENT, a);
    theme_slot_color(api, host, YIA_THEME_COLOR_ACCENT_2, b);

    t = clamp01(t);
    out[0] = a[0] + (b[0] - a[0]) * t;
    out[1] = a[1] + (b[1] - a[1]) * t;
    out[2] = a[2] + (b[2] - a[2]) * t;
    out[3] = alpha;
}

void ui_theme_copy_alpha(float out[4], const float src[4], float alpha)
{
    out[0] = src[0];
    out[1] = src[1];
    out[2] = src[2];
    out[3] = src[3] * alpha;
}

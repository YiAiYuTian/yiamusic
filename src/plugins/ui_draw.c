#include "ui_draw.h"
#include "ui_theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ui_path_file_name(const char* path, char* out, size_t cap)
{
    const char* base = path != NULL ? strrchr(path, '/') : NULL;
    const char* base2 = path != NULL ? strrchr(path, '\\') : NULL;
    if (base2 != NULL && (base == NULL || base2 > base))
    {
        base = base2;
    }
    if (base != NULL)
    {
        base++;
    }
    snprintf(out, cap, "%s", base != NULL ? base : (path != NULL ? path : ""));
}

int ui_debug_on(void)
{
    static int enabled = -1;
    if (enabled < 0)
    {
#ifdef _MSC_VER
        char* value = NULL;
        size_t value_len = 0;
        if (_dupenv_s(&value, &value_len, "YIA_UI_DEBUG") == 0)
        {
            enabled = (value != NULL) ? 1 : 0;
            free(value);
        }
        else
        {
            enabled = 0;
        }
#else
        enabled = getenv("YIA_UI_DEBUG") != NULL ? 1 : 0;
#endif
    }
    return enabled;
}

void ui_debug_rect(const yia_host_api_t* api, void* host,
                   float x, float y, float w, float h, const char* label)
{
    if (!ui_debug_on())
    {
        return;
    }
    float ring[4];
    float text[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_WARN, 0.85f, ring);
    ui_theme_color(api, host, YIA_THEME_COLOR_WARN, 0.95f, text);
    api->draw_rounded_rect_outline(host, x, y, w, h, 3.0f, 1.0f, ring);
    if (label != NULL && label[0] != '\0')
    {
        api->draw_text(host, x + 3.0f, y + 2.0f, label, 9.0f, text);
    }
}

void ui_draw_card(const yia_host_api_t* api, void* host,
                  float x, float y, float w, float h, float radius)
{
    float s = (radius > 0.0f) ? radius / 18.0f : 1.0f;
    float ring[4];
    float bg[4];
    float lift[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.28f, ring);
    ui_theme_color(api, host, YIA_THEME_COLOR_SCRIM, 0.96f, bg);
    ui_theme_color(api, host, YIA_THEME_COLOR_PANEL, 0.05f, lift);
    api->draw_rounded_rect(host, x, y, w, h, radius, bg);
    api->draw_rounded_rect(host, x, y, w, h, radius, lift);
    api->draw_rounded_rect_outline(host, x, y, w, h, radius, 1.2f * s, ring);
    ui_debug_rect(api, host, x, y, w, h, NULL);
}

float ui_panel_centered_y(const ui_layout_t* layout, float panel_height)
{
    if (layout == NULL)
    {
        return 0.0f;
    }
    float s = layout->scale;
    float top = 16.0f * s;
    float bottom = layout->bar_y - 36.0f * s;
    if (bottom < top + panel_height)
    {
        return top;
    }
    return top + ((bottom - top) - panel_height) * 0.5f;
}

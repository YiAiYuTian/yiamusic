#include "ui_settings.h"
#include "ui_draw.h"
#include "ui_theme.h"

#include <stdio.h>
#include <math.h>
static const char* visual_style_label(void* host, const yia_host_api_t* api, int style)
{
    static const char* const builtin_keys[4] = {
        "style_bars", "style_comet", "style_wave", "style_ring"
    };
    if (style >= 0 && style < 4)
    {
        return api->get_ui_text(host, builtin_keys[style]);
    }
    int plugin_index = style - 4;
    if (plugin_index >= 0 && plugin_index < api->get_visual_style_count(host))
    {
        const char* name = api->get_visual_style_name(host, plugin_index);
        if (name != NULL)
        {
            return name;
        }
    }
    return "-";
}
static void draw_settings_row(const yia_host_api_t* api, void* host, const ui_layout_t* layout,
                              float x, float y, float w, const char* label,
                              const char* value, float s)
{
    float label_rgba[4];
    float value_rgba[4];
    float line[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.75f, label_rgba);
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.92f, value_rgba);
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.12f, line);

    float size = layout->panel_label_size;
    api->draw_text(host, x, y, label, size, label_rgba);
    float value_w = api->measure_text(host, value, size);
    api->draw_text(host, x + w - value_w, y, value, size, value_rgba);
    api->draw_line(host, x, y + 22.0f * s, x + w, y + 22.0f * s, 1.0f * s, line);
}

/* F3：设置面板（外观 / 播放 / 音频；只读展示，快捷键仍可操作） */
void ui_settings_draw(void* host, const yia_host_api_t* api, const ui_layout_t* layout,
                      int* tab, const char* loop_label, double now)
{
    float s = layout->scale;
    if ((*tab) < 0 || (*tab) > 4)
    {
        (*tab) = 0;
    }
    int panel_rows = ((*tab) == 0) ? 7 : (((*tab) == 1) ? 7 : (((*tab) == 4) ? 2 : (((*tab) == 3) ? 7 : 6)));
    float w = 620.0f * s;
    float h = 100.0f * s + (float)panel_rows * layout->panel_row_h + 24.0f * s;
    float x = ((float)layout->width - w) * 0.5f;
    float y = ui_panel_centered_y(layout, h);

    ui_draw_card(api, host, x, y, w, h, layout->panel_radius);

    float header[4];
    float hint[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.95f, header);
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.75f, hint);

    api->draw_text(host, x + layout->panel_pad, y + 16.0f * s,
                   api->get_ui_text(host, "settings_title"), layout->panel_title_size, header);

    float hint_size = 10.5f * s;
    const char* hint_text = api->get_ui_text(host, "settings_hint");
    float hint_w = api->measure_text(host, hint_text, hint_size);
    api->draw_text(host, x + w - layout->panel_pad - hint_w, y + 19.0f * s,
                   hint_text, hint_size, hint);

    const char* labels[5];
    labels[0] = api->get_ui_text(host, "settings_tab_view");
    labels[1] = api->get_ui_text(host, "settings_tab_play");
    labels[2] = api->get_ui_text(host, "settings_tab_audio");
    labels[3] = api->get_ui_text(host, "settings_tab_stars");
    labels[4] = api->get_ui_text(host, "settings_tab_dl");
    api->ui_tabs(host, 0x5E77ULL, (x + layout->panel_pad) / s, (y + 46.0f * s) / s,
                 (w - 2.0f * layout->panel_pad) / s, 34.0f, labels, 5, tab);

    float row_x = x + layout->panel_pad;
    float row_w = w - 2.0f * layout->panel_pad;
    float row_y = y + 100.0f * s;
    float row_h = layout->panel_row_h;
    char value[160];

    if ((*tab) == 4)
    {
        /* 桌面歌词：字号 / 不透明度（实时滑块） */
        float dl_size = 30.0f;
        float dl_opacity = 0.55f;
        if (api->get_desktop_lyrics_style != NULL)
        {
            api->get_desktop_lyrics_style(host, &dl_size, &dl_opacity);
        }
        int dl_changed = 0;
        const char* dl_labels[2];
        dl_labels[0] = api->get_ui_text(host, "dl_size");
        dl_labels[1] = api->get_ui_text(host, "dl_opacity");
        float dl_values[2] = { dl_size, dl_opacity };
        float dl_min[2] = { 20.0f, 0.2f };
        float dl_max[2] = { 48.0f, 1.0f };
        char dl_text[2][32];

        for (int i = 0; i < 2; i++)
        {
            float label_rgba[4];
            float value_rgba[4];
            ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.85f, label_rgba);
            ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.92f, value_rgba);
            api->draw_text(host, row_x, row_y + (row_h - 11.0f * s) * 0.5f,
                           dl_labels[i], layout->panel_label_size, label_rgba);

            float slider_x = (row_x + 92.0f * s) / s;
            float slider_y = (row_y + (row_h - 8.0f * s) * 0.5f) / s;
            float slider_w = (row_w - 92.0f * s - 62.0f * s) / s;
            float v = dl_values[i];
            if (api->ui_slider != NULL)
            {
                v = api->ui_slider(host, 0x444C5300ULL + (uint64_t)i,
                                   slider_x, slider_y, slider_w,
                                   v, dl_min[i], dl_max[i]);
            }
            if (fabsf(v - dl_values[i]) > 0.0005f)
            {
                dl_values[i] = v;
                dl_changed = 1;
            }
            if (i == 0)
            {
                snprintf(dl_text[i], sizeof(dl_text[i]), "%.0f", (double)dl_values[i]);
            }
            else
            {
                snprintf(dl_text[i], sizeof(dl_text[i]), "%.2f", (double)dl_values[i]);
            }
            float vw = api->measure_text(host, dl_text[i], layout->panel_label_size);
            api->draw_text(host, row_x + row_w - vw,
                           row_y + (row_h - 11.0f * s) * 0.5f,
                           dl_text[i], layout->panel_label_size, value_rgba);
            row_y += row_h;
        }
        if (dl_changed && api->set_desktop_lyrics_style != NULL)
        {
            api->set_desktop_lyrics_style(host, dl_values[0], dl_values[1]);
        }
    }
    else if ((*tab) == 3)
    {
        /* 星空页：状态行 + 6 个实时滑块（0..1 / 速度 0..3 / 亮度 0..2） */
        {
            const float* bg_slot = api->get_theme_color(host, YIA_THEME_COLOR_BG);
            int light = bg_slot != NULL &&
                        (0.2126f * bg_slot[0] + 0.7152f * bg_slot[1] +
                         0.0722f * bg_slot[2]) > 0.45f;
            float label_rgba[4];
            float value_rgba[4];
            ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.85f, label_rgba);
            ui_theme_color(api, host, light ? YIA_THEME_COLOR_WARN : YIA_THEME_COLOR_TEXT,
                           0.90f, value_rgba);
            char status[96];
            snprintf(status, sizeof(status), "%s",
                     light ? api->get_ui_text(host, "star_off_light")
                           : api->get_ui_text(host, "star_on"));
            api->draw_text(host, row_x, row_y + (row_h - 11.0f * s) * 0.5f,
                           api->get_ui_text(host, "star_status"),
                           layout->panel_label_size, label_rgba);
            api->draw_text(host, row_x + 92.0f * s, row_y + (row_h - 11.0f * s) * 0.5f,
                           status, layout->panel_label_size, value_rgba);
            row_y += row_h;
        }
        float sv[6] = { 0.2f, 0.85f, 1.0f, 1.0f, 0.35f, 0.25f };
        if (api->get_starfield != NULL)
        {
            api->get_starfield(host, sv);
        }
        const char* star_labels[6];
        star_labels[0] = api->get_ui_text(host, "star_density");
        star_labels[1] = api->get_ui_text(host, "star_twinkle");
        star_labels[2] = api->get_ui_text(host, "star_speed");
        star_labels[3] = api->get_ui_text(host, "star_brightness");
        star_labels[4] = api->get_ui_text(host, "star_meteor");
        star_labels[5] = api->get_ui_text(host, "star_nebula");
        const float star_min[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
        const float star_max[6] = { 1.0f, 1.0f, 3.0f, 2.0f, 1.0f, 1.0f };
        int star_changed = 0;

        for (int i = 0; i < 6; i++)
        {
            float label_rgba[4];
            float value_rgba[4];
            ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.85f, label_rgba);
            ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.92f, value_rgba);
            api->draw_text(host, row_x, row_y + (row_h - 11.0f * s) * 0.5f,
                           star_labels[i], layout->panel_label_size, label_rgba);

            float slider_x = (row_x + 92.0f * s) / s;
            float slider_y = (row_y + (row_h - 8.0f * s) * 0.5f) / s;
            float slider_w = (row_w - 92.0f * s - 62.0f * s) / s;
            float v = 0.0f;
            if (api->ui_slider != NULL)
            {
                v = api->ui_slider(host, 0x5354415200ULL + (uint64_t)i,
                                   slider_x, slider_y, slider_w,
                                   sv[i], star_min[i], star_max[i]);
            }
            else
            {
                v = sv[i];
            }
            if (fabsf(v - sv[i]) > 0.0005f)
            {
                sv[i] = v;
                star_changed = 1;
            }

            char value_text[32];
            snprintf(value_text, sizeof(value_text), "%.2f", (double)sv[i]);
            float value_w = api->measure_text(host, value_text, layout->panel_label_size);
            api->draw_text(host, row_x + row_w - value_w,
                           row_y + (row_h - 11.0f * s) * 0.5f,
                           value_text, layout->panel_label_size, value_rgba);
            row_y += row_h;
        }

        if (star_changed && api->set_starfield != NULL)
        {
            api->set_starfield(host, sv[0], sv[1], sv[2], sv[3], sv[4], sv[5]);
            api->log_ex(host, YIA_LOG_INFO,
                        "builtin_ui: 星空 密度=%.2f 闪烁=%.2f 速度=%.2f 亮度=%.2f 流星=%.2f 星云=%.2f",
                        (double)sv[0], (double)sv[1], (double)sv[2],
                        (double)sv[3], (double)sv[4], (double)sv[5]);
        }
    }
    else if ((*tab) == 0)
    {
        int theme_index = api->get_theme(host);
        snprintf(value, sizeof(value), "%s", api->get_theme_name(host, theme_index));
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_theme"), value, s);
        row_y += row_h;

        int visual = api->get_visual_style(host);
        snprintf(value, sizeof(value), "%s", visual_style_label(host, api, visual));
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_visual"), value, s);
        row_y += row_h;

        snprintf(value, sizeof(value), "%s",
                 api->is_fullscreen(host) ? api->get_ui_text(host, "settings_yes")
                                          : api->get_ui_text(host, "settings_no"));
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_fullscreen"), value, s);
        row_y += row_h;

        yia_ui_metrics_t metrics;
        api->get_ui_metrics(host, &metrics);
        snprintf(value, sizeof(value), "%.2fx", (double)metrics.scale);
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_scale"), value, s);
        row_y += row_h;

        snprintf(value, sizeof(value), "%d", api->get_track_count(host));
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_tracks"), value, s);
        row_y += row_h;

        snprintf(value, sizeof(value), "v%d", YIA_PLUGIN_API_VERSION);
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_sdk"), value, s);
        row_y += row_h;

        /* 主题色板：6 套主题的强调色，点击立即切换（当前主题带焦点环） */
        {
            float palette_rgba[4];
            float swatch_ring[4];
            float current_ring[4];
            ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.85f, palette_rgba);
            ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.35f, swatch_ring);
            ui_theme_color(api, host, YIA_THEME_COLOR_FOCUS, 0.95f, current_ring);
            api->draw_text(host, row_x, row_y + (row_h - 11.0f * s) * 0.5f,
                           api->get_ui_text(host, "settings_palette"),
                           layout->panel_label_size, palette_rgba);

            int theme_count = api->get_theme_count(host);
            float mouse_x = 0.0f;
            float mouse_y = 0.0f;
            int mouse_inside = 0;
            if (api->get_mouse_state != NULL)
            {
                api->get_mouse_state(host, &mouse_x, &mouse_y, &mouse_inside);
            }
            int pressed = api->get_mouse_pressed != NULL ? api->get_mouse_pressed(host) : 0;

            float cx = row_x + 210.0f * s;
            float cy = row_y + row_h * 0.5f;
            for (int i = 0; i < theme_count; i++)
            {
                float color[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
                const float* accent = api->get_theme_color_at != NULL
                                          ? api->get_theme_color_at(host, i, YIA_THEME_COLOR_ACCENT)
                                          : api->get_theme_color(host, YIA_THEME_COLOR_ACCENT);
                if (accent != NULL)
                {
                    color[0] = accent[0];
                    color[1] = accent[1];
                    color[2] = accent[2];
                    color[3] = 1.0f;
                }
                float px = cx + (float)i * 26.0f * s;
                api->draw_circle(host, px, cy, 7.0f * s, color);
                api->draw_circle(host, px, cy, 9.0f * s,
                                 (i == theme_index) ? current_ring : swatch_ring);

                if (mouse_inside)
                {
                    float dx = mouse_x - px;
                    float dy = mouse_y - cy;
                    if (dx * dx + dy * dy <= 12.0f * s * 12.0f * s)
                    {
                        api->mark_plugin_ui_hover(host);
                        if (pressed)
                        {
                            api->set_theme(host, i);
                            char toast[96];
                            snprintf(toast, sizeof(toast), "%s: %s",
                                     api->get_ui_text(host, "theme"),
                                     api->get_theme_name(host, i));
                            api->toast(host, toast);
                        }
                    }
                }
            }
        }
    }
    else if ((*tab) == 1)
    {
        snprintf(value, sizeof(value), "%.0f%%", (double)(api->get_volume(host) * 100.0f));
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_volume"), value, s);
        row_y += row_h;

        snprintf(value, sizeof(value), "%.2fx", (double)api->get_speed(host));
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_speed"), value, s);
        row_y += row_h;

        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_loop"),
                          loop_label, s);
        row_y += row_h;

        snprintf(value, sizeof(value), "%d", api->get_favorite_count(host));
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_favorites"), value, s);
        row_y += row_h;

        yia_play_entry_t history[16];
        int history_count = api->get_play_history(host, history, 16);
        snprintf(value, sizeof(value), "%d", history_count);
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_history"), value, s);
        row_y += row_h;

        int sleep_minutes = api->get_sleep_minutes(host);
        if (sleep_minutes > 0)
        {
            double remain = api->get_sleep_deadline(host) - now;
            if (remain < 0.0)
            {
                remain = 0.0;
            }
            snprintf(value, sizeof(value), "%s", api->format_time(host, remain));
        }
        else
        {
            snprintf(value, sizeof(value), "%s", api->get_ui_text(host, "settings_off"));
        }
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_sleep"), value, s);
        row_y += row_h;

        if (api->get_ab_active(host) && api->get_ab_end(host) > api->get_ab_start(host))
        {
            snprintf(value, sizeof(value), "%s - %s",
                     api->format_time(host, api->get_ab_start(host)),
                     api->format_time(host, api->get_ab_end(host)));
        }
        else
        {
            snprintf(value, sizeof(value), "%s", api->get_ui_text(host, "settings_off"));
        }
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_ab"), value, s);
    }
    else
    {
        int bit_rate = 0;
        int sample_rate = 0;
        int channels = 0;
        const char* codec = NULL;
        api->get_audio_format(host, &bit_rate, &sample_rate, &channels, &codec);
        yia_track_info_t track;
        int has_track = api->get_track_info(host, &track);

        snprintf(value, sizeof(value), "%s", codec != NULL ? codec : "-");
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_format"), value, s);
        row_y += row_h;

        if (sample_rate >= 1000)
        {
            snprintf(value, sizeof(value), "%.1f kHz", (double)sample_rate / 1000.0);
        }
        else
        {
            snprintf(value, sizeof(value), "%d Hz", sample_rate);
        }
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_sample"), value, s);
        row_y += row_h;

        snprintf(value, sizeof(value), "%d", channels);
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_channels"), value, s);
        row_y += row_h;

        if (bit_rate > 0)
        {
            snprintf(value, sizeof(value), "%d kbps", bit_rate / 1000);
        }
        else
        {
            snprintf(value, sizeof(value), "-");
        }
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_bitrate"), value, s);
        row_y += row_h;

        snprintf(value, sizeof(value), "%s",
                 has_track ? api->format_time(host, track.duration) : "-");
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_duration"), value, s);
        row_y += row_h;

        int eq_bands = api->get_eq_band_count(host);
        int custom = 0;
        for (int i = 0; i < eq_bands; i++)
        {
            float gain = api->get_eq_gain(host, i);
            if (gain > 0.1f || gain < -0.1f)
            {
                custom = 1;
                break;
            }
        }
        draw_settings_row(api, host, layout, row_x, row_y, row_w,
                          api->get_ui_text(host, "settings_eq"),
                          api->get_ui_text(host, custom ? "settings_eq_custom" : "settings_eq_flat"), s);
    }
}



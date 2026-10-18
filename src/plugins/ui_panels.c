#include "ui_panels.h"
#include "ui_draw.h"
#include "ui_theme.h"

#include <stdio.h>
#include <math.h>
#include <string.h>

/* ---------- 歌词面板 ---------- */

void ui_panels_draw_lyrics(void* host, const yia_host_api* api,
                           const ui_layout* layout, int open, int* sel)
{
    if (!open || layout == NULL || sel == NULL)
    {
        return;
    }

    int count = api->get_lyrics_line_count(host);
    float s = layout->scale;
    float w = 620.0f * s;
    int visible = 12;
    float line_h = 26.0f * s;
    float header_h = 78.0f * s;
    float h = header_h + (float)visible * line_h + 18.0f * s;
    float x = ((float)layout->width - w) * 0.5f;
    float y = ui_panel_centered_y(layout, h);

    float dim[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_SHADOW, 0.45f, dim);
    api->draw_quad(host, 0.0f, 0.0f, (float)layout->width, (float)layout->height, dim);

    ui_draw_card(api, host, x, y, w, h, layout->panel_radius);

    float title_rgba[4];
    float hint_rgba[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.95f, title_rgba);
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.72f, hint_rgba);
    api->draw_text(host, x + layout->panel_pad, y + 16.0f * s,
                   api->get_ui_text(host, "lyrics_panel_title"),
                   layout->panel_title_size, title_rgba);

    float hint_size = 10.5f * s;
    const char* hint_text = api->get_ui_text(host, "lyrics_panel_hint");
    float hint_w = api->measure_text(host, hint_text, hint_size);
    api->draw_text(host, x + w - layout->panel_pad - hint_w, y + 19.0f * s,
                   hint_text, hint_size, hint_rgba);

    /* 歌词偏移（[ ] 调整）：让用户看到当前值 */
    {
        char offset_text[96];
        snprintf(offset_text, sizeof(offset_text), "%s %+.1fs  %s",
                 api->get_ui_text(host, "lyrics_offset"),
                 api->get_lyrics_offset(host),
                 api->get_ui_text(host, "lyrics_offset_hint"));
        api->draw_text(host, x + layout->panel_pad, y + 40.0f * s,
                       offset_text, 10.5f * s, hint_rgba);
    }

    float divider[4];
    ui_theme_copy_alpha(divider, api->get_theme_color(host, YIA_THEME_COLOR_DIVIDER), 0.10f);
    api->draw_quad(host, x + layout->panel_pad, y + 60.0f * s,
                   w - 2.0f * layout->panel_pad, 1.0f, divider);

    float list_y = y + header_h;
    if (count <= 0)
    {
        api->draw_text(host, x + layout->panel_pad, list_y + 24.0f * s,
                       api->get_ui_text(host, "lyrics_panel_empty"),
                       13.5f * s, hint_rgba);
        return;
    }

    /* 滚轮滚动选中行 */
    float wheel = api->get_mouse_wheel(host);
    if (wheel != 0.0f)
    {
        *sel -= (int)(wheel > 0.0f ? 3.0f : -3.0f);
    }
    if (*sel < 0) *sel = 0;
    if (*sel > count - 1) *sel = count - 1;

    int first = *sel - visible / 2;
    int max_first = count - visible;
    if (max_first < 0) max_first = 0;
    if (first > max_first) first = max_first;
    if (first < 0) first = 0;

    int current = api->find_lyrics_line(host,
                                        api->get_position(host) + api->get_lyrics_offset(host));

    for (int i = first; i < first + visible && i < count; i++)
    {
        float row_y = list_y + (float)(i - first) * line_h;
        int is_sel = (i == *sel);
        int is_current = (i == current);

        if (is_sel)
        {
            float hl[4];
            ui_theme_copy_alpha(hl, api->get_theme_color(host, YIA_THEME_COLOR_PANEL), 0.45f);
            api->draw_rounded_rect(host, x + 12.0f * s, row_y + 1.0f * s,
                                   w - 24.0f * s, line_h - 2.0f * s, 8.0f * s, hl);
            float bar[4];
            ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.9f, bar);
            api->draw_rounded_rect(host, x + 12.0f * s, row_y + 6.0f * s,
                                   2.5f * s, line_h - 12.0f * s, 1.25f * s, bar);
        }

        float color[4];
        if (is_sel)
        {
            ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 1.0f, color);
        }
        else if (is_current)
        {
            ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.95f, color);
        }
        else
        {
            ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.72f, color);
        }

        const char* text = api->get_lyrics_line_text(host, i);
        if (text == NULL) text = "";
        api->draw_text_ellipsized(host, x + layout->panel_pad, row_y + 5.0f * s,
                                  text, 13.5f * s, color,
                                  w - 2.0f * layout->panel_pad);

        if (is_current)
        {
            float dot[4];
            ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.9f, dot);
            api->draw_circle(host, x + w - layout->panel_pad - 4.0f * s,
                             row_y + line_h * 0.5f, 2.5f * s, dot);
        }
    }
}

void ui_panels_draw_help(void* host, const yia_host_api* api, const ui_layout* layout, int open)
{
    static const char* const lines[] = {
        "help_play", "help_seek", "help_track", "help_volume", "help_mute",
        "help_loop", "help_speed", "help_ab", "help_sleep", "help_fav",
        "help_lyrics", "help_visual", "help_theme", "help_list",
        "help_list_nav", "help_multi", "help_delete", "help_help", "help_filter", "help_locate", "help_lyrics_panel", "help_desktop_lyrics", "help_mini", "help_close"
    };
    if (!open)
    {
        return;
    }

    int count = (int)(sizeof(lines) / sizeof(lines[0]));
    float s = layout->scale;
    float w = 560.0f * s;

    /* 安全区：顶到「进度条上方」；窗口太矮时先缩行高，仍放不下则分两栏 */
    float top = 16.0f * s;
    float bottom = layout->bar_y - 36.0f * s;
    float avail = bottom - top;
    if (avail < 120.0f * s)
    {
        avail = 120.0f * s;
    }
    int columns = 1;
    int rows = count;
    float line_h = 26.0f * s;
    float header_h = 80.0f * s;
    if ((float)count * line_h + header_h > avail)
    {
        columns = 2;
        rows = (count + 1) / 2;
        line_h = 22.0f * s;
        header_h = 64.0f * s;
    }
    if ((float)rows * line_h + header_h > avail)
    {
        line_h = (avail - header_h) / (float)rows;
        if (line_h < 14.0f * s)
        {
            line_h = 14.0f * s;
        }
    }
    float body_size = 15.0f * s;
    if (body_size > line_h * 0.66f)
    {
        body_size = line_h * 0.66f;
    }

    float h = (float)rows * line_h + header_h;
    float x = ((float)layout->width - w) * 0.5f;
    float y = top + (avail - h) * 0.5f;
    if (y < top)
    {
        y = top;
    }
    float mx = 0.0f;
    float my = 0.0f;
    int inside = 0;
    api->get_mouse_state(host, &mx, &my, &inside);
    if (inside && mx >= x && mx <= x + w && my >= y && my <= y + h)
    {
        api->mark_plugin_ui_hover(host);
    }

    float dim[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_SHADOW, 0.45f, dim);
    api->draw_quad(host, 0.0f, 0.0f, (float)layout->width, (float)layout->height, dim);

    float ring[4];
    float bg[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.35f, ring);
    ui_theme_color(api, host, YIA_THEME_COLOR_SCRIM, 0.97f, bg);
    api->draw_rounded_rect(host, x, y, w, h, layout->panel_radius, bg);
    api->draw_rounded_rect_outline(host, x, y, w, h, layout->panel_radius, 1.5f * s, ring);
    ui_debug_rect(api, host, x, y, w, h, "help");

    const char* title = api->get_ui_text(host, "help_title");
    float title_size = 20.0f * s;
    float title_w = api->measure_text(host, title, title_size);
    float title_rgba[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 1.0f, title_rgba);
    api->draw_text(host, x + (w - title_w) * 0.5f, y + 20.0f * s,
                   title, title_size, title_rgba);

    float key_rgba[4];
    float desc_rgba[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.95f, key_rgba);
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.88f, desc_rgba);

    float col_w = w / (float)columns;
    float desc_dx = (columns > 1) ? 112.0f * s : 170.0f * s;
    float body_y = y + 56.0f * s;
    for (int i = 0; i < count; i++)
    {
        int col = i / rows;
        int row = i % rows;
        float base_x = x + 26.0f * s + col_w * (float)col;
        float ly = body_y + (float)row * line_h;

        const char* text = api->get_ui_text(host, lines[i]);
        char buffer[192];
        snprintf(buffer, sizeof(buffer), "%s", text);

        char* sep = strchr(buffer, '|');
        if (sep != NULL)
        {
            *sep = '\0';
            api->draw_text(host, base_x, ly, buffer, body_size, key_rgba);
            api->draw_text(host, base_x + desc_dx, ly, sep + 1, body_size, desc_rgba);
        }
        else
        {
            api->draw_text(host, base_x, ly, buffer, body_size, desc_rgba);
        }
    }
}

/* 窗口按钮（右上角）：最小化 / 关闭；无边框窗口需要插件自绘入口 */

static int mini_hit(void* host, const yia_host_api* api, float x, float y, float w, float h)
{
    float mx = 0.0f;
    float my = 0.0f;
    int inside = 0;
    api->get_mouse_state(host, &mx, &my, &inside);
    return inside && mx >= x && mx <= x + w && my >= y && my <= y + h;
}

void ui_panels_draw_mini(void* host, const yia_host_api* api, ui_mini_action* action)
{
    if (action == NULL)
    {
        return;
    }
    action->quit = 0;
    action->restore = 0;
    action->toggle_pause = 0;

    int w = 0;
    int h = 0;
    api->get_window_size(host, &w, &h);
    float ms = (float)h / 160.0f;
    if (ms < 0.5f)
    {
        ms = 0.5f;
    }

    yia_track_info track;
    int has_track = api->get_track_info(host, &track);

    /* 封面 / 占位黑胶 */
    float art_x = 12.0f * ms;
    float art_y = 12.0f * ms;
    float art_size = 96.0f * ms;
    if (has_track && api->has_album_art(host))
    {
        api->draw_album_art_ex(host, art_x, art_y, art_size, art_size, 2);
    }
    else
    {
        float disc[4];
        float accent[4];
        ui_theme_color(api, host, YIA_THEME_COLOR_PANEL, 0.65f, disc);
        ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.85f, accent);
        api->draw_circle(host, art_x + art_size * 0.5f, art_y + art_size * 0.5f,
                         art_size * 0.42f, disc);
        api->draw_circle(host, art_x + art_size * 0.5f, art_y + art_size * 0.5f,
                         art_size * 0.07f, accent);
    }

    /* 标题 / 歌手 */
    float text_x = 120.0f * ms;
    float text_w = (float)w - text_x - 74.0f * ms;
    if (text_w < 40.0f * ms)
    {
        text_w = 40.0f * ms;
    }
    float title_rgba[4];
    float artist_rgba[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.95f, title_rgba);
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.80f, artist_rgba);
    if (has_track && track.title != NULL && track.title[0] != '\0')
    {
        api->draw_text_ellipsized(host, text_x, 22.0f * ms, track.title,
                                  17.0f * ms, title_rgba, text_w);
    }
    else
    {
        api->draw_text(host, text_x, 22.0f * ms,
                       api->get_ui_text(host, "empty_title"), 17.0f * ms, title_rgba);
    }
    if (has_track && track.artist != NULL && track.artist[0] != '\0')
    {
        api->draw_text_ellipsized(host, text_x, 46.0f * ms, track.artist,
                                  12.0f * ms, artist_rgba, text_w);
    }

    /* 进度 */
    double position = api->get_position(host);
    double duration = api->get_duration(host);
    float ratio = duration > 0.0 ? (float)(position / duration) : 0.0f;
    if (ratio < 0.0f) ratio = 0.0f;
    if (ratio > 1.0f) ratio = 1.0f;

    float bar_x = text_x;
    float bar_y = 88.0f * ms;
    float bar_w = (float)w - text_x - 16.0f * ms;
    float bar_h = 3.0f * ms;
    float track_bg[4];
    float fill[4];
    ui_theme_copy_alpha(track_bg, api->get_theme_color(host, YIA_THEME_COLOR_PANEL), 0.30f);
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.95f, fill);
    api->draw_rounded_rect(host, bar_x, bar_y, bar_w, bar_h, bar_h * 0.5f, track_bg);
    if (ratio > 0.0f)
    {
        api->draw_rounded_rect(host, bar_x, bar_y, bar_w * ratio, bar_h,
                               bar_h * 0.5f, fill);
        api->draw_circle(host, bar_x + bar_w * ratio, bar_y + bar_h * 0.5f,
                         3.5f * ms, fill);
    }

    /* 时间 */
    char time_text[64];
    snprintf(time_text, sizeof(time_text), "%s / %s",
             api->format_time(host, position), api->format_time(host, duration));
    api->draw_text(host, bar_x, 98.0f * ms, time_text, 10.0f * ms, artist_rgba);

    /* 还原 / 关闭按钮 */
    float btn = 22.0f * ms;
    float close_x = (float)w - 12.0f * ms - btn;
    float restore_x = close_x - btn - 6.0f * ms;
    float btn_y = 10.0f * ms;

    int hover_restore = mini_hit(host, api, restore_x, btn_y, btn, btn);
    int hover_close = mini_hit(host, api, close_x, btn_y, btn, btn);
    if (hover_restore || hover_close)
    {
        api->mark_plugin_ui_hover(host);
    }

    float btn_bg[4];
    float icon[4];
    const float* bg_slot = api->get_theme_color(host, YIA_THEME_COLOR_BG);
    int light = bg_slot != NULL &&
                (0.2126f * bg_slot[0] + 0.7152f * bg_slot[1] + 0.0722f * bg_slot[2]) > 0.45f;
    if (light)
    {
        ui_theme_color(api, host, YIA_THEME_COLOR_SCRIM, hover_restore ? 0.98f : 0.72f, btn_bg);
    }
    else
    {
        ui_theme_color(api, host, YIA_THEME_COLOR_PANEL, hover_restore ? 0.45f : 0.20f, btn_bg);
    }
    api->draw_rounded_rect(host, restore_x, btn_y, btn, btn, 6.0f * ms, btn_bg);
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, light ? 0.85f : 0.85f, icon);
    api->draw_rounded_rect_outline(host, restore_x + 7.0f * ms, btn_y + 7.0f * ms,
                                   8.0f * ms, 8.0f * ms, 1.5f * ms, 1.2f * ms, icon);

    if (light)
    {
        ui_theme_color(api, host, hover_close ? YIA_THEME_COLOR_WARN : YIA_THEME_COLOR_SCRIM,
                       hover_close ? 0.35f : 0.72f, btn_bg);
    }
    else
    {
        ui_theme_color(api, host, hover_close ? YIA_THEME_COLOR_WARN : YIA_THEME_COLOR_PANEL,
                       hover_close ? 0.55f : 0.20f, btn_bg);
    }
    api->draw_rounded_rect(host, close_x, btn_y, btn, btn, 6.0f * ms, btn_bg);
    if (light)
    {
        ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, hover_close ? 1.0f : 0.80f, icon);
    }
    else
    {
        ui_theme_color(api, host, hover_close ? YIA_THEME_COLOR_TEXT : YIA_THEME_COLOR_DIM,
                       hover_close ? 0.95f : 0.80f, icon);
    }
    api->draw_line(host, close_x + 7.0f * ms, btn_y + 7.0f * ms,
                   close_x + btn - 7.0f * ms, btn_y + btn - 7.0f * ms, 1.4f * ms, icon);
    api->draw_line(host, close_x + btn - 7.0f * ms, btn_y + 7.0f * ms,
                   close_x + 7.0f * ms, btn_y + btn - 7.0f * ms, 1.4f * ms, icon);

    /* 封面：悬停显示播放/暂停，点击切换 */
    int hover_art = mini_hit(host, api, art_x, art_y, art_size, art_size);
    if (hover_art)
    {
        api->mark_plugin_ui_hover(host);
        float scrim[4];
        ui_theme_copy_alpha(scrim, api->get_theme_color(host, YIA_THEME_COLOR_SCRIM), 0.55f);
        api->draw_circle(host, art_x + art_size * 0.5f, art_y + art_size * 0.5f,
                         art_size * 0.28f, scrim);
        float glyph[4];
        ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.95f, glyph);
        float cx = art_x + art_size * 0.5f;
        float cy = art_y + art_size * 0.5f;
        if (api->get_state(host) == YIA_STATE_PLAYING)
        {
            api->draw_quad(host, cx - 5.0f * ms, cy - 7.0f * ms, 3.5f * ms, 14.0f * ms, glyph);
            api->draw_quad(host, cx + 1.5f * ms, cy - 7.0f * ms, 3.5f * ms, 14.0f * ms, glyph);
        }
        else
        {
            api->draw_triangle(host, cx - 4.0f * ms, cy - 7.0f * ms,
                               cx - 4.0f * ms, cy + 7.0f * ms,
                               cx + 7.0f * ms, cy, glyph);
        }
    }

    if (api->get_mouse_pressed(host))
    {
        if (hover_close)
        {
            action->quit = 1;
        }
        else if (hover_restore || mini_hit(host, api, text_x, 16.0f * ms, text_w, 34.0f * ms))
        {
            action->restore = 1;
        }
        else if (hover_art)
        {
            action->toggle_pause = 1;
        }
    }
}

void ui_panels_draw_favorites(void* host, const yia_host_api* api, const ui_layout* layout, int* sel)
{

    int count = api->get_favorite_count(host);
    float s = layout->scale;
    int visible = count > 8 ? 8 : (count > 0 ? count : 1);
    float row_h = 26.0f * s;
    float w = 500.0f * s;
    float h = 92.0f * s + (float)visible * row_h;
    float x = ((float)layout->width - w) * 0.5f;
    float y = ui_panel_centered_y(layout, h);

    ui_draw_card(api, host, x, y, w, h, layout->panel_radius);

    float header[4];
    float hint[4];
    float dim[4];
    float text[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.95f, header);
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.75f, hint);
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.60f, dim);
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.90f, text);

    api->draw_text(host, x + 18.0f * s, y + 14.0f * s,
                   api->get_ui_text(host, "fav_title"), 14.0f * s, header);

    float hint_size = 10.5f * s;
    const char* hint_text = api->get_ui_text(host, "fav_hint");
    float hint_w = api->measure_text(host, hint_text, hint_size);
    api->draw_text(host, x + w - 18.0f * s - hint_w, y + 17.0f * s,
                   hint_text, hint_size, hint);

    if (count <= 0)
    {
        api->draw_text(host, x + 18.0f * s, y + 52.0f * s,
                       api->get_ui_text(host, "fav_empty"), 12.0f * s, dim);
        return;
    }

    int offset = 0;
    if ((*sel) >= visible)
    {
        offset = (*sel) - visible + 1;
    }
    if (offset > count - visible)
    {
        offset = count - visible;
    }
    if (offset < 0)
    {
        offset = 0;
    }

    float row_y = y + 46.0f * s;
    for (int row = 0; row < visible; row++)
    {
        int index = offset + row;
        if (index >= count)
        {
            break;
        }

        const char* path = api->get_favorite_path(host, index);
        char name[256];
        ui_path_file_name(path, name, sizeof(name));
        char* dot = strrchr(name, '.');
        if (dot != NULL && dot != name)
        {
            *dot = '\0';
        }

        int selected = index == (*sel);
        if (selected)
        {
            float highlight[4];
            float bar[4];
            ui_theme_copy_alpha(highlight, api->get_theme_color(host, YIA_THEME_COLOR_PANEL), 0.55f);
            ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.90f, bar);
            api->draw_rounded_rect(host, x + 10.0f * s, row_y - 3.0f * s,
                                   w - 20.0f * s, row_h, 8.0f * s, highlight);
            api->draw_rounded_rect(host, x + 16.0f * s, row_y + 2.0f * s,
                                   2.0f * s, row_h - 10.0f * s, 1.0f * s, bar);
        }

        float heart[4];
        float name_color[4];
        ui_theme_color(api, host, YIA_THEME_COLOR_WARN, 0.90f, heart);
        ui_theme_color(api, host,
                       selected ? YIA_THEME_COLOR_ACCENT : YIA_THEME_COLOR_TEXT,
                       selected ? 0.95f : 0.85f, name_color);
        api->draw_text(host, x + 26.0f * s, row_y, "♥", 13.0f * s, heart);
        api->draw_text_ellipsized(host, x + 46.0f * s, row_y, name,
                                  13.0f * s, name_color, w - 70.0f * s);
        row_y += row_h;
    }
}

void ui_panels_draw_eq(void* host, const yia_host_api* api, const ui_layout* layout,
                       int* sel, const char* preset_name)
{

    int bands = api->get_eq_band_count(host);
    if (bands <= 0)
    {
        bands = 10;
    }
    if (bands > 16)
    {
        bands = 16;
    }
    if ((*sel) < 0 || (*sel) >= bands)
    {
        (*sel) = 0;
    }

    float s = layout->scale;
    float w = 560.0f * s;
    float h = 320.0f * s;
    float x = ((float)layout->width - w) * 0.5f;
    float y = ui_panel_centered_y(layout, h);

    ui_draw_card(api, host, x, y, w, h, layout->panel_radius);

    float header[4];
    float hint[4];
    float dim[4];
    float accent[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.95f, header);
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.80f, hint);
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.30f, dim);
    ui_theme_color(api, host, YIA_THEME_COLOR_ACCENT, 0.95f, accent);

    api->draw_text(host, x + 18.0f * s, y + 14.0f * s,
                   api->get_ui_text(host, "eq_title"), 15.0f * s, header);

    /* 当前预设（P 切换；手动调整后显示“自定义”），与标题同一行 */
    {
        char preset_text[96];
        snprintf(preset_text, sizeof(preset_text), "%s: %s",
                 api->get_ui_text(host, "eq_preset"),
                 (preset_name != NULL && preset_name[0] != '\0')
                     ? preset_name
                     : api->get_ui_text(host, "eq_custom"));
        float title_w = api->measure_text(host, api->get_ui_text(host, "eq_title"),
                                          15.0f * s);
        api->draw_text(host, x + 18.0f * s + title_w + 10.0f * s, y + 17.0f * s,
                       preset_text, 10.0f * s, hint);
    }

    float hint_size = 10.5f * s;
    const char* hint_text = api->get_ui_text(host, "eq_hint");
    float hint_w = api->measure_text(host, hint_text, hint_size);
    api->draw_text(host, x + w - 18.0f * s - hint_w, y + 17.0f * s,
                   hint_text, hint_size, hint);

    float top = y + 56.0f * s;
    float bottom = y + h - 40.0f * s;
    float slider_h = bottom - top;
    float spacing = (w - 48.0f * s) / (float)bands;
    float slider_w = spacing * 0.5f;
    if (slider_w > 26.0f * s)
    {
        slider_w = 26.0f * s;
    }

    /* 0 dB 基线 */
    float zero_y = top + slider_h * 0.5f;
    api->draw_line(host, x + 24.0f * s, zero_y, x + w - 24.0f * s, zero_y,
                   1.0f * s, dim);

    for (int i = 0; i < bands; i++)
    {
        float gain = api->get_eq_gain(host, i);
        float value = (gain + 12.0f) / 24.0f;
        if (value < 0.0f) value = 0.0f;
        if (value > 1.0f) value = 1.0f;

        float slider_x = x + 24.0f * s + spacing * ((float)i + 0.5f) - slider_w * 0.5f;
        api->ui_slider_vertical(host, 0x4551000000ULL + (uint64_t)i,
                                slider_x, top, slider_w, slider_h, &value);

        float new_gain = value * 24.0f - 12.0f;
        if (fabsf(new_gain - gain) > 0.2f)
        {
            api->set_eq_gain(host, i, new_gain);
            gain = new_gain;
        }

        char label[8];
        snprintf(label, sizeof(label), "%d", i + 1);
        float label_w = api->measure_text(host, label, 10.0f * s);
        float label_color[4];
        ui_theme_color(api, host,
                       i == (*sel) ? YIA_THEME_COLOR_ACCENT : YIA_THEME_COLOR_DIM,
                       i == (*sel) ? 1.0f : 0.6f, label_color);
        api->draw_text(host, x + 24.0f * s + spacing * ((float)i + 0.5f) - label_w * 0.5f,
                       y + h - 30.0f * s, label, 10.0f * s, label_color);

        if (i == (*sel))
        {
            char gain_text[32];
            snprintf(gain_text, sizeof(gain_text), "%+.1f dB", gain);
            float gain_w = api->measure_text(host, gain_text, 11.0f * s);
            api->draw_text(host, x + 24.0f * s + spacing * ((float)i + 0.5f) - gain_w * 0.5f,
                           top - 16.0f * s, gain_text, 11.0f * s, accent);
        }
    }
}

void ui_panels_draw_info(void* host, const yia_host_api* api, const ui_layout* layout)
{

    float s = layout->scale;
    float w = 330.0f * s;
    float row_h = 22.0f * s;
    const int rows = 6;
    float h = 50.0f * s + (float)rows * row_h + 10.0f * s;
    float x = (float)layout->width - w - 24.0f * s;
    float y = layout->art_y;
    if (api->has_album_art(host))
    {
        y += layout->art_size + 14.0f * s;
    }
    if (y + h > layout->bar_y - 20.0f * s)
    {
        y = layout->bar_y - 20.0f * s - h;
    }
    if (y < 16.0f * s)
    {
        y = 16.0f * s;
    }

    ui_draw_card(api, host, x, y, w, h, layout->panel_radius);

    float header[4];
    float label[4];
    float value[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.95f, header);
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.75f, label);
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.88f, value);

    api->draw_text(host, x + 18.0f * s, y + 14.0f * s,
                   api->get_ui_text(host, "info_header"), 13.0f * s, header);

    yia_track_info track;
    int has_track = api->get_track_info(host, &track);
    if (!has_track)
    {
        api->draw_text(host, x + 18.0f * s, y + 44.0f * s,
                       api->get_ui_text(host, "info_empty"), 13.0f * s, value);
        return;
    }

    int bit_rate = 0;
    int sample_rate = 0;
    int channels = 0;
    const char* codec = NULL;
    api->get_audio_format(host, &bit_rate, &sample_rate, &channels, &codec);

    const char* label_keys[6] = {
        "info_format", "info_sample", "info_channels",
        "info_bitrate", "info_duration", "info_path"
    };

    float ly = y + 40.0f * s;
    for (int i = 0; i < rows; i++)
    {
        api->draw_text(host, x + 18.0f * s, ly,
                       api->get_ui_text(host, label_keys[i]), 11.5f * s, label);

        char buf[160];
        buf[0] = '\0';
        if (i == 0)
        {
            snprintf(buf, sizeof(buf), "%s", codec != NULL ? codec : "-");
        }
        else if (i == 1)
        {
            if (sample_rate >= 1000)
            {
                snprintf(buf, sizeof(buf), "%.1f kHz", (double)sample_rate / 1000.0);
            }
            else
            {
                snprintf(buf, sizeof(buf), "%d Hz", sample_rate);
            }
        }
        else if (i == 2)
        {
            snprintf(buf, sizeof(buf), "%d ch", channels);
        }
        else if (i == 3)
        {
            if (bit_rate > 0)
            {
                snprintf(buf, sizeof(buf), "%d kbps", bit_rate / 1000);
            }
            else
            {
                snprintf(buf, sizeof(buf), "-");
            }
        }
        else if (i == 4)
        {
            snprintf(buf, sizeof(buf), "%s", api->format_time(host, track.duration));
        }

        if (i == 5)
        {
            api->draw_text_ellipsized(host, x + 110.0f * s, ly, track.path,
                                      11.5f * s, value, w - 128.0f * s);
        }
        else
        {
            api->draw_text(host, x + 110.0f * s, ly, buf, 12.0f * s, value);
        }
        ly += row_h;
    }
}

void ui_panels_draw_history(void* host, const yia_host_api* api, const ui_layout* layout, int* sel)
{

    yia_play_entry entries[8];
    int count = api->get_play_history(host, entries, 8);
    float s = layout->scale;
    float w = 470.0f * s;
    float row_h = 24.0f * s;
    int rows = count > 0 ? count : 1;
    float h = 50.0f * s + (float)rows * row_h + 10.0f * s;
    float x = ((float)layout->width - w) * 0.5f;
    float y = ui_panel_centered_y(layout, h);

    ui_draw_card(api, host, x, y, w, h, layout->panel_radius);

    float header[4];
    float dim[4];
    float value[4];
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.95f, header);
    ui_theme_color(api, host, YIA_THEME_COLOR_DIM, 0.65f, dim);
    ui_theme_color(api, host, YIA_THEME_COLOR_TEXT, 0.88f, value);

    api->draw_text(host, x + 18.0f * s, y + 14.0f * s,
                   api->get_ui_text(host, "history_header"), 13.0f * s, header);

    {
        float hint_size = 10.0f * s;
        const char* hint_text = api->get_ui_text(host, "history_hint");
        float hint_w = api->measure_text(host, hint_text, hint_size);
        api->draw_text(host, x + w - 18.0f * s - hint_w, y + 17.0f * s,
                       hint_text, hint_size, dim);
    }

    if (count <= 0)
    {
        api->draw_text(host, x + 18.0f * s, y + 44.0f * s,
                       api->get_ui_text(host, "history_empty"), 12.5f * s, value);
        return;
    }

    if (sel != NULL && (*sel < 0 || *sel >= count))
    {
        *sel = 0;
    }
    float ly = y + 42.0f * s;
    for (int i = 0; i < count; i++)
    {
        if (sel != NULL && i == *sel)
        {
            float hi[4];
            ui_theme_color(api, host, YIA_THEME_COLOR_PANEL, 0.50f, hi);
            api->draw_rounded_rect(host, x + 10.0f * s, ly - 3.0f * s,
                                   w - 20.0f * s, row_h, 8.0f * s, hi);
        }

        char index_text[8];
        snprintf(index_text, sizeof(index_text), "%02d", i + 1);
        api->draw_text(host, x + 18.0f * s, ly, index_text, 11.5f * s, dim);

        char name[256];
        ui_path_file_name(entries[i].path, name, sizeof(name));
        char* dot = strrchr(name, '.');
        if (dot != NULL && dot != name)
        {
            *dot = '\0';
        }
        api->draw_text_ellipsized(host, x + 48.0f * s, ly, name,
                                  12.5f * s, value, w - 66.0f * s);
        ly += row_h;
    }
}


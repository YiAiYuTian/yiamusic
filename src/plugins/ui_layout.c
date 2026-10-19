#include "ui_layout.h"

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

void ui_layout_update(ui_layout_t* l, float window_w, float window_h)
{
    const float base_w = 1280.0f;
    float s = window_w / base_w;

    if (s < 0.85f)
    {
        s = 0.85f;
    }
    if (s > 1.8f)
    {
        s = 1.8f;
    }

    l->width = window_w;
    l->height = window_h;
    l->scale = s;
    l->row_h = 58.0f * s;

    /* 底部播放栏：宽度随窗口 66%，居中；距底 66px（基准） */
    l->bar_w = clampf(window_w * 0.66f, 360.0f, 1360.0f);
    l->bar_x = (window_w - l->bar_w) * 0.5f;
    l->bar_y = window_h - 66.0f * s;

    l->title_size = 19.0f * s;
    /* 标题固定落在频谱基线（0.80H）之下的安全区，不同窗口高度下都不会插进条形里 */
    l->title_y = window_h * 0.80f + 8.0f * s;
    l->subtitle_size = 12.0f * s;
    l->subtitle_y = l->title_y + 26.0f * s;

    l->hint_x = 24.0f * s;
    l->hint_y = window_h - 30.0f * s;
    l->hint_size = 14.0f * s;

    /* 歌词：视口中心 30% 高、最大宽度 80%，行高 44px（基准） */
    l->lyric_center_x = window_w * 0.5f;
    l->lyric_center_y = window_h * 0.30f;
    l->lyric_max_w = window_w * 0.80f;
    l->lyric_line_h = 44.0f * s;
    l->lyric_base_size = 26.0f * s;
    l->lyric_side_size = 15.0f * s;

    /* 封面：右上角 150px（基准），距上 66、距右 16 */
    l->art_size = 150.0f * s;
    l->art_x = window_w - l->art_size - 16.0f * s;
    l->art_y = 66.0f * s;

    /* 频谱：左右各留 4%，条形基线 80%、最大高度 46%；彗星 82%/44% */
    l->spectrum_x = window_w * 0.04f;
    l->spectrum_w = window_w * 0.92f;
    l->bars_baseline = window_h * 0.80f;
    l->bars_max_h = window_h * 0.46f;
    l->comet_baseline = window_h * 0.82f;
    l->comet_max_h = window_h * 0.44f;
    l->wave_center = window_h * 0.50f;
    l->wave_amp = window_h * 0.20f;
    l->ring_center_y = window_h * 0.47f;
    {
        float min_dim = window_w < window_h ? window_w : window_h;
        l->ring_base_r = min_dim * 0.17f;
        l->ring_max_amp = min_dim * 0.26f;
    }

    /* 列表面板：宽 30%（钳制），上下留白 84/96，表头 64 */
    l->list_w = clampf(window_w * 0.30f, 300.0f * s, 460.0f * s);
    l->list_h = window_h - 84.0f - 96.0f;
    l->list_y = 84.0f;
    l->list_header_h = 64.0f;
    l->list_content_y = l->list_y + l->list_header_h;
    l->list_inset = 24.0f * s;

    /* toast：顶部 56px 处，左右内边距 28、上下 13 */
    l->toast_y = 56.0f * s;
    l->toast_size = 19.0f * s;
    l->toast_pad_x = 56.0f * s;
    l->toast_pad_y = 26.0f * s;

    /* 浮层面板视觉令牌：4px 栅格 + 统一字号 */
    l->panel_pad = 24.0f * s;
    l->panel_radius = 18.0f * s;
    l->panel_row_h = 30.0f * s;
    l->panel_title_size = 15.0f * s;
    l->panel_label_size = 12.5f * s;

    l->mask_w = 48.0f * s;
}

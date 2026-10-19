#ifndef YIA_UI_LAYOUT_H
#define YIA_UI_LAYOUT_H

/*
 * 内置界面的布局令牌层（ui_layout_t）：
 * 所有"几何常量 + 比例"集中在这里，按窗口尺寸一次算好，绘制函数只读结果。
 * 约定：基准 1280×800；scale 按宽度自适应并钳制到 0.85..1.8。
 */

typedef struct ui_layout_s
{
    float width, height;
    float scale;              /* 以 1280 宽为基准的缩放 */
    float row_h;              /* 列表行高 */

    /* 底部播放栏 */
    float bar_x, bar_y, bar_w;
    float title_y, title_size;
    float subtitle_y, subtitle_size;
    float hint_x, hint_y, hint_size;

    /* 歌词 */
    float lyric_center_x, lyric_center_y, lyric_max_w;
    float lyric_base_size, lyric_side_size, lyric_line_h;

    /* 封面 */
    float art_x, art_y, art_size;

    /* 频谱视觉（四种风格共用基准区域，各自保留基线/高度） */
    float spectrum_x, spectrum_w;
    float bars_baseline, bars_max_h;
    float comet_baseline, comet_max_h;
    float wave_center, wave_amp;
    float ring_center_y, ring_base_r, ring_max_amp;

    /* 播放列表面板 */
    float list_w, list_h, list_y, list_header_h, list_content_y, list_inset;

    /* toast */
    float toast_y, toast_size, toast_pad_x, toast_pad_y;

    /* 浮层面板视觉令牌（统一圆角/内边距/行高/字号） */
    float panel_pad;          /* 24*s */
    float panel_radius;       /* 18*s */
    float panel_row_h;        /* 30*s */
    float panel_title_size;   /* 15*s */
    float panel_label_size;   /* 12.5*s */

    /* 标题跑马灯两侧遮罩宽度 */
    float mask_w;
} ui_layout_t;

void ui_layout_update(ui_layout_t* layout, float window_w, float window_h);

#endif /* YIA_UI_LAYOUT_H */

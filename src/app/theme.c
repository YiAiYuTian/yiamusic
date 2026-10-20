#include "app/theme.h"
#include "utils/std.h"
#include "utils/logger.h"

#include <SDL3/SDL.h>

struct ui_theme_s
{
    const char* name;
    float colors[YIA_COLOR_COUNT][4];
};

static const struct ui_theme_s g_themes[YIA_THEME_COUNT] = {
    /* warm：暖琥珀（与原 UI 配色一致，切换后视觉不变） */
    { "warm",
      { { 0.016f, 0.018f, 0.028f, 1.0f },   /* BG */
        { 1.0f,   1.0f,   1.0f,   0.14f },  /* PANEL */
        { 0.92f,  0.68f,  0.38f,  1.0f },   /* ACCENT */
        { 0.95f,  0.93f,  0.88f,  1.0f },   /* TEXT */
        { 0.72f,  0.67f,  0.60f,  0.95f },  /* DIM */
        { 0.63f,  0.58f,  0.51f,  0.25f },  /* DIVIDER */
        { 0.95f,  0.45f,  0.40f,  1.0f },   /* WARN */
        { 0.012f, 0.012f, 0.018f, 1.0f },   /* BG_TOP */
        { 0.055f, 0.040f, 0.028f, 1.0f },   /* BG_BOTTOM */
        { 0.010f, 0.010f, 0.014f, 1.0f },   /* SCRIM */
        { 0.0f,   0.0f,   0.0f,   1.0f },   /* SHADOW */
        { 0.93f,  0.46f,  0.36f,  1.0f },   /* ACCENT_2 */
        { 0.55f,  0.40f,  0.24f,  1.0f },   /* ACCENT_SOFT */
        { 1.0f,   0.82f,  0.55f,  1.0f } }  /* FOCUS */
    },
    /* ink：水墨（宣纸底、墨字、朱砂） */
    { "ink",
      { { 0.900f, 0.875f, 0.815f, 1.0f },  /* BG */
        { 0.0f,   0.0f,   0.0f,   0.10f },  /* PANEL */
        { 0.62f,  0.20f,  0.15f,  1.0f },   /* ACCENT（朱砂） */
        { 0.12f,  0.12f,  0.11f,  1.0f },   /* TEXT（墨） */
        { 0.35f,  0.34f,  0.32f,  0.95f },  /* DIM */
        { 0.20f,  0.20f,  0.18f,  0.25f },  /* DIVIDER */
        { 0.72f,  0.18f,  0.14f,  1.0f },   /* WARN */
        { 0.945f, 0.920f, 0.860f, 1.0f },   /* BG_TOP */
        { 0.835f, 0.800f, 0.730f, 1.0f },   /* BG_BOTTOM */
        { 0.985f, 0.982f, 0.972f, 1.0f },   /* SCRIM */
        { 0.0f,   0.0f,   0.0f,   1.0f },   /* SHADOW */
        { 0.16f,  0.34f,  0.36f,  1.0f },   /* ACCENT_2（墨青） */
        { 0.72f,  0.45f,  0.38f,  1.0f },   /* ACCENT_SOFT */
        { 0.46f,  0.13f,  0.10f,  1.0f } }  /* FOCUS */
    },
    /* celadon：青瓷（粉青底、松烟字、茶褐） */
    { "celadon",
      { { 0.720f, 0.820f, 0.760f, 1.0f },  /* BG */
        { 0.0f,   0.0f,   0.0f,   0.09f },  /* PANEL */
        { 0.18f,  0.40f,  0.33f,  1.0f },   /* ACCENT（青瓷绿） */
        { 0.12f,  0.16f,  0.14f,  1.0f },   /* TEXT */
        { 0.34f,  0.40f,  0.36f,  0.95f },  /* DIM */
        { 0.22f,  0.28f,  0.24f,  0.25f },  /* DIVIDER */
        { 0.68f,  0.24f,  0.16f,  1.0f },   /* WARN */
        { 0.820f, 0.900f, 0.840f, 1.0f },   /* BG_TOP */
        { 0.610f, 0.740f, 0.665f, 1.0f },   /* BG_BOTTOM */
        { 0.972f, 0.980f, 0.970f, 1.0f },   /* SCRIM */
        { 0.0f,   0.0f,   0.0f,   1.0f },   /* SHADOW */
        { 0.45f,  0.33f,  0.22f,  1.0f },   /* ACCENT_2（茶褐） */
        { 0.62f,  0.70f,  0.64f,  1.0f },   /* ACCENT_SOFT */
        { 0.12f,  0.32f,  0.26f,  1.0f } }  /* FOCUS */
    },
    /* dusk：暮山（灰紫暮色、深紫强调，浅色纸感） */
    { "dusk",
      { { 0.780f, 0.680f, 0.720f, 1.0f },  /* BG */
        { 0.0f,   0.0f,   0.0f,   0.10f },  /* PANEL */
        { 0.44f,  0.26f,  0.43f,  1.0f },   /* ACCENT（暮紫） */
        { 0.14f,  0.12f,  0.15f,  1.0f },   /* TEXT */
        { 0.38f,  0.34f,  0.40f,  0.95f },  /* DIM */
        { 0.32f,  0.25f,  0.34f,  0.22f },  /* DIVIDER */
        { 0.52f,  0.10f,  0.12f,  1.0f },   /* WARN */
        { 0.880f, 0.790f, 0.820f, 1.0f },   /* BG_TOP */
        { 0.650f, 0.540f, 0.600f, 1.0f },   /* BG_BOTTOM */
        { 0.980f, 0.972f, 0.985f, 1.0f },   /* SCRIM */
        { 0.0f,   0.0f,   0.0f,   1.0f },   /* SHADOW */
        { 0.36f,  0.26f,  0.10f,  1.0f },   /* ACCENT_2（暮金） */
        { 0.68f,  0.55f,  0.68f,  1.0f },   /* ACCENT_SOFT */
        { 0.34f,  0.16f,  0.34f,  1.0f } }  /* FOCUS */
    },
    /* plum：梅影（暖粉纸、梅红、黛青） */
    { "plum",
      { { 0.860f, 0.740f, 0.740f, 1.0f },  /* BG */
        { 0.0f,   0.0f,   0.0f,   0.10f },  /* PANEL */
        { 0.60f,  0.22f,  0.28f,  1.0f },   /* ACCENT（梅红） */
        { 0.16f,  0.11f,  0.12f,  1.0f },   /* TEXT */
        { 0.40f,  0.31f,  0.33f,  0.95f },  /* DIM */
        { 0.40f,  0.25f,  0.28f,  0.22f },  /* DIVIDER */
        { 0.70f,  0.20f,  0.16f,  1.0f },   /* WARN */
        { 0.930f, 0.830f, 0.830f, 1.0f },   /* BG_TOP */
        { 0.760f, 0.620f, 0.640f, 1.0f },   /* BG_BOTTOM */
        { 0.980f, 0.962f, 0.956f, 1.0f },   /* SCRIM */
        { 0.0f,   0.0f,   0.0f,   1.0f },   /* SHADOW */
        { 0.26f,  0.34f,  0.38f,  1.0f },   /* ACCENT_2（黛青） */
        { 0.78f,  0.55f,  0.55f,  1.0f },   /* ACCENT_SOFT */
        { 0.45f,  0.15f,  0.20f,  1.0f } }  /* FOCUS */
    },
    /* paper：纸白（浅色日间，关闭星空、背景用满亮度） */
    { "paper",
      { { 0.949f, 0.933f, 0.902f, 1.0f },  /* BG */
        { 0.0f,   0.0f,   0.0f,   0.10f },  /* PANEL（浅底用黑色叠层） */
        { 0.66f,  0.30f,  0.13f,  1.0f },   /* ACCENT（赤陶） */
        { 0.13f,  0.12f,  0.11f,  1.0f },   /* TEXT */
        { 0.36f,  0.33f,  0.29f,  0.95f },  /* DIM */
        { 0.25f,  0.22f,  0.18f,  0.25f },  /* DIVIDER */
        { 0.78f,  0.20f,  0.16f,  1.0f },   /* WARN */
        { 0.976f, 0.965f, 0.941f, 1.0f },   /* BG_TOP */
        { 0.925f, 0.898f, 0.847f, 1.0f },   /* BG_BOTTOM */
        { 0.988f, 0.980f, 0.965f, 1.0f },   /* SCRIM（浅色面板/衬底） */
        { 0.0f,   0.0f,   0.0f,   1.0f },   /* SHADOW */
        { 0.24f,  0.47f,  0.46f,  1.0f },   /* ACCENT_2（青绿） */
        { 0.86f,  0.62f,  0.47f,  1.0f },   /* ACCENT_SOFT */
        { 0.52f,  0.22f,  0.08f,  1.0f } }  /* FOCUS */
    }
};

struct text_pair_s
{
    const char* key;
    const char* zh;
    const char* en;
};

static const struct text_pair_s g_texts[] = {
    /* 播放模式 / 视觉风格 */
    { "loop_all",       "顺序播放",   "Loop All" },
    { "loop_random",    "随机播放",   "Shuffle" },
    { "loop_one",       "单曲循环",   "Repeat One" },
    { "loop_off",       "不循环",     "No Loop" },
    { "style_bars",     "频谱",       "Bars" },
    { "style_comet",    "彗星",       "Comet" },
    { "style_waveform", "波形",       "Waveform" },
    { "style_circular", "环形",       "Circular" },
    { "style_custom",   "自定义",     "Custom" },

    /* 界面常驻文案 */
    { "live",           "LIVE",       "LIVE" },
    { "playlist",       "播放列表",   "Playlist" },
    { "radio",          "网络电台",   "Radio" },
    { "next",           "下一首",     "Next" },
    { "prev",           "上一首",     "Prev" },
    { "theme",          "主题",       "Theme" },
    { "favorites",      "已收藏",     "Favorited" },
    { "favorite",       "收藏",       "Favorite" },
    { "unfavorite",     "取消收藏",   "Unfavorite" },
    { "move_up",        "上移",       "Move Up" },
    { "move_down",      "下移",       "Move Down" },
    { "remove",         "移除",       "Remove" },
    { "playlist_header","播放列表 · %d 首", "Playlist · %d tracks" },
    { "playlist_total", "总时长 %s",         "Total %s" },
    { "filter_empty",   "无匹配",            "No matches" },
    { "filter_header",  "筛选：%s · %d/%d",  "Filter: %s · %d/%d" },
    { "filter_prompt",  "筛选：输入关键字 · 共 %d 首", "Filter: type to search · %d tracks" },
    { "lyrics_offset",      "偏移",         "Offset" },
    { "lyrics_offset_hint", "[ ] 调整",     "[ ] adjust" },
    { "lyrics_panel_title", "歌词",         "Lyrics" },
    { "lyrics_panel_hint",  "↑↓ 选择 · Enter 跳转 · Esc 关闭", "Up/Down · Enter seek · Esc close" },
    { "lyrics_panel_empty", "暂无歌词", "No lyrics" },
    { "hint_bar",
      "空格 播放 · Tab 列表 · H 收藏 · A/B 循环 · T 定时 · V 视觉 · S 保存 · F 音乐",
      "Space Play · Tab List · H Favorite · A/B Loop · T Sleep · V Visual · S Save · F Music" },
    { "ab_range",       "A-B 循环 %s ~ %s", "A-B %s ~ %s" },
    { "ab_point",       "A 点 %s",    "A at %s" },
    { "sleep_remaining","定时 %d:%02d", "Sleep %d:%02d" },

    /* 文件对话框过滤器 */
    { "file_audio",     "音频文件",   "Audio files" },
    { "file_all",       "所有文件",   "All files" },

    /* 播放 / 队列提示 */
    { "toast_cannot_remove_current", "正在播放的曲目不能移除", "Can't remove the playing track" },
    { "toast_play_failed",   "播放失败: %s", "Playback failed: %s" },
    { "toast_open_failed",   "无法打开: %s", "Cannot open: %s" },
    { "toast_added",         "已添加 %d 首音乐", "Added %d tracks" },
    { "toast_no_audio_found","没有找到可播放的音频文件", "No playable audio found" },
    { "toast_no_playable_audio", "没有可播放的音频文件", "No playable audio" },
    { "toast_no_playable",   "播放列表中无可播放音频", "No playable audio in playlist" },
    { "toast_playlist_done", "播放列表已播完", "Playlist finished" },
    { "toast_removed_current","已移除当前曲目", "Removed current track" },
    { "toast_paused",        "已暂停", "Paused" },
    { "toast_resumed",       "继续播放", "Resumed" },
    { "toast_next",          "下一首", "Next" },
    { "toast_prev",          "上一首", "Previous" },
    { "toast_fwd",           "快进 +5 秒", "Forward +5s" },
    { "toast_back",          "快退 -5 秒", "Back -5s" },
    { "toast_oom",           "内存不足", "Out of memory" },

    /* 播放列表文件 */
    { "toast_playlist_empty",   "播放列表为空，无需保存", "Playlist is empty" },
    { "toast_no_save_dir",      "无法定位保存目录", "Save directory not found" },
    { "toast_save_failed",      "保存播放列表失败", "Failed to save playlist" },
    { "toast_saved",            "已保存播放列表（%d 首）", "Playlist saved (%d tracks)" },
    { "toast_open_playlist_failed", "无法打开播放列表", "Cannot open playlist" },
    { "toast_playlist_invalid", "播放列表无效", "Invalid playlist" },
    { "toast_cue_failed",       "CUE 解析失败", "CUE parse failed" },
    { "toast_cue_added",        "已展开 %d 个 CUE 分轨", "Expanded %d CUE tracks" },

    /* 收藏 / 歌词 / A-B / 睡眠 / 倍速 / 音量 / 主题 */
    { "toast_favorited",     "已收藏", "Added to favorites" },
    { "toast_unfavorited",   "已取消收藏", "Removed from favorites" },
    { "toast_lyrics_offset", "歌词偏移 %+.1f 秒", "Lyrics offset %+.1f s" },
    { "toast_ab_cleared",    "A-B 循环已清除", "A-B loop cleared" },
    { "toast_ab_start",      "A 点 %s，按 B 设终点", "A at %s, press B for end" },
    { "toast_ab_need_a",     "先按 A 设循环起点", "Press A first" },
    { "toast_ab_end_early",  "终点须晚于起点 0.5 秒以上", "End must be 0.5s after start" },
    { "toast_ab_set",        "A-B 循环 %s ~ %s", "A-B %s ~ %s" },
    { "toast_sleep_cancelled","睡眠定时已取消", "Sleep timer cancelled" },
    { "toast_sleep_set",     "%d 分钟后暂停播放", "Pause in %d min" },
    { "toast_sleep_done",    "睡眠定时结束，已暂停播放", "Sleep timer finished, paused" },
    { "toast_loop",          "循环模式: %s", "Loop: %s" },
    { "toast_speed",         "倍速 %.2fx", "Speed %.2fx" },
    { "toast_effect",        "视觉效果: %s", "Visual: %s" },
    { "toast_effect_plugin", "视觉效果: %s（插件）", "Visual: %s (plugin)" },
    { "toast_volume",        "音量 %d%%", "Volume %d%%" },
    { "toast_muted",         "已静音", "Muted" },

    /* F1 快捷键帮助层（"按键|说明"） */
    { "help_title",    "快捷键",              "Shortcuts" },
    { "help_play",     "空格|播放 / 暂停",     "Space|Play / Pause" },
    { "on",            "开",                  "On" },
    { "off",           "关",                  "Off" },
    { "help_seek",     "← →|快退 / 快进 5 秒", "Left/Right|Seek ±5s" },
    { "help_track",    "Ctrl+← →|上一首 / 下一首", "Ctrl+Left/Right|Prev / Next" },
    { "help_volume",   "↑ ↓|音量 ±5%",        "Up/Down|Volume ±5%" },
    { "help_mute",     "M|静音",              "M|Mute" },
    { "help_loop",     "L|循环模式",           "L|Loop mode" },
    { "help_speed",    ", .|倍速",             ", .|Speed" },
    { "help_ab",       "A / B|A-B 循环",       "A / B|A-B loop" },
    { "help_sleep",    "T|睡眠定时",           "T|Sleep timer" },
    { "help_fav",      "H|收藏",              "H|Favorite" },
    { "help_lyrics",   "[ ]|歌词偏移",         "[ ]|Lyrics offset" },
    { "help_visual",   "V / 1-4|视觉效果",     "V / 1-4|Visual style" },
    { "help_theme",    "C|切换主题",           "C|Theme" },
    { "help_list",     "Tab|播放列表",         "Tab|Playlist" },
    { "help_filter",   "Ctrl+F|筛选列表",      "Ctrl+F|Filter list" },
    { "help_locate",   "Ctrl+L|定位当前曲目",   "Ctrl+L|Locate playing" },
    { "help_lyrics_panel", "F8|歌词面板",      "F8|Lyrics panel" },
    { "help_list_nav", "↑ ↓ + Enter|列表移动 / 播放", "Up/Down + Enter|Navigate / Play" },
    { "help_multi",    "Shift+↑↓|范围选择",     "Shift+Up/Down|Range select" },
    { "help_delete",   "Del|移除选中",          "Del|Remove selected" },
    { "help_help",     "F1|帮助",              "F1|Help" },
    { "help_mini",     "F9|迷你模式",           "F9|Mini mode" },
    { "help_close",    "Esc|关闭面板 / 退出",  "Esc|Close / Quit" },

    /* 音频信息 / 最近播放 */
    { "info_header",    "音频信息",   "Audio Info" },
    { "info_format",    "格式",       "Format" },
    { "info_sample",    "采样率",     "Sample rate" },
    { "info_channels",  "声道",       "Channels" },
    { "info_bitrate",   "码率",       "Bitrate" },
    { "info_duration",  "时长",       "Duration" },
    { "info_path",      "路径",       "Path" },
    { "info_empty",     "暂无曲目",   "No track" },
    { "history_header", "最近播放",   "Recently Played" },
    { "history_empty",  "暂无记录",   "No history" },
    { "history_hint",   "↑↓ 选择 · Enter 播放 · Esc 关闭", "Up/Down · Enter play · Esc close" },
    { "history_not_in_list", "曲目已不在播放列表", "Track not in playlist" },

    /* 空状态 */
    { "empty_title",   "还没有曲目",                     "No tracks yet" },
    { "empty_hint1",   "把音频文件或文件夹拖进窗口",       "Drop audio files or folders here" },
    { "empty_hint2",   "或按 F 添加音乐 · O 打开文件夹",   "or press F to add music · O for folder" },
    { "empty_formats", "FLAC / MP3 / WAV / OGG / M4A / CUE / 网络流", "FLAC / MP3 / WAV / OGG / M4A / CUE / stream" },

    /* 均衡器 */
    { "eq_title", "均衡器",                                   "Equalizer" },
    { "eq_hint",  "← → 选择 · ↑ ↓ 调整 · R 重置 · P 预设 · E 关闭",   "Left/Right select · Up/Down adjust · R reset · P preset · E close" },
    { "eq_preset", "预设",                                    "Preset" },
    { "eq_custom", "自定义",                                  "Custom" },

    /* 设置面板（F3） */
    { "settings_title",      "设置",         "Settings" },
    { "settings_tab_view",   "外观",         "Appearance" },
    { "settings_tab_play",   "播放",         "Playback" },
    { "settings_tab_audio",  "音频",         "Audio" },
    { "settings_tab_stars",  "星空",         "Stars" },
    { "settings_tab_lyrics", "歌词动效",     "Lyrics FX" },
    { "lyrics_fx_plain",     "普通点亮",     "Plain" },
    { "lyrics_fx_scatter",   "随机弹字",     "Scatter" },
    { "lyrics_fx_glitch",   "故障",         "Glitch" },
    { "lyrics_fx_typewriter","打字机",      "Typewriter" },
    { "lyrics_fx_wave",     "波浪",         "Wave" },
    { "lyrics_fx_ink",      "墨滴",         "Ink" },
    { "star_status",         "星空状态",     "Stars" },
    { "star_on",             "开启",         "On" },
    { "star_off_light",      "浅色主题下自动关闭", "Auto-off in light theme" },
    { "star_density",        "星点密度",     "Star density" },
    { "star_twinkle",        "闪烁",         "Twinkle" },
    { "star_speed",          "漂移速度",     "Drift speed" },
    { "star_brightness",     "亮度",         "Brightness" },
    { "star_meteor",         "流星",         "Meteors" },
    { "star_nebula",         "星云",         "Nebula" },
    { "settings_hint",       "← → 切换页 · F3 / Esc 关闭", "Left/Right switch · F3 / Esc close" },
    { "settings_theme",      "主题",         "Theme" },
    { "settings_visual",     "视觉效果",     "Visual style" },
    { "settings_fullscreen", "全屏",         "Fullscreen" },
    { "settings_scale",      "界面缩放",     "UI scale" },
    { "settings_palette",    "主题色板（点击 / [ ]）", "Palette (click)" },
    { "settings_tracks",     "曲目数",       "Tracks" },
    { "settings_sdk",        "SDK 版本",     "SDK version" },
    { "settings_volume",     "音量",         "Volume" },
    { "settings_speed",      "倍速",         "Speed" },
    { "settings_loop",       "循环",         "Loop" },
    { "settings_favorites",  "收藏",         "Favorites" },
    { "settings_history",    "最近播放",     "History" },
    { "settings_sleep",      "睡眠定时",     "Sleep timer" },
    { "settings_ab",         "A-B 循环",     "A-B loop" },
    { "settings_off",        "关闭",         "Off" },
    { "settings_format",     "格式",         "Format" },
    { "settings_sample",     "采样率",       "Sample rate" },
    { "settings_channels",   "声道",         "Channels" },
    { "settings_bitrate",    "码率",         "Bitrate" },
    { "settings_duration",   "时长",         "Duration" },
    { "settings_eq",         "均衡器",       "Equalizer" },
    { "settings_eq_flat",    "平坦",         "Flat" },
    { "settings_eq_custom",  "已调整",       "Custom" },
    { "settings_yes",        "是",           "Yes" },
    { "settings_no",         "否",           "No" },

    /* 内置视觉风格名（id 0..3；插件风格用 get_visual_style_name） */
    { "style_bars",  "频谱", "Bars" },
    { "style_comet", "彗星", "Comet" },
    { "style_wave",  "波形", "Wave" },
    { "style_ring",  "环形", "Ring" },

    /* 收藏面板 */
    { "fav_title", "收藏",                                   "Favorites" },
    { "fav_empty", "还没有收藏的曲目（按 H 收藏当前曲）",     "No favorites yet (press H to favorite)" },
    { "fav_hint",  "↑ ↓ 选择 · Enter 播放 · F4 / Esc 关闭",  "Up/Down select · Enter play · F4 / Esc close" },

    /* 搜索 */
    { "search_label",       "搜索",                 "Search" },
    { "search_placeholder", "输入关键字…",           "Type to search…" },
    { "search_count",       "%d 个匹配",            "%d matches" },
    { "search_hint",        "Enter 播放 · ↑↓ 切换 · Esc 关闭", "Enter play · Up/Down cycle · Esc close" }
};
#define YIA_TEXT_COUNT ((int)(sizeof(g_texts) / sizeof(g_texts[0])))

static int g_theme_index = YIA_THEME_WARM;
static int g_lang = YIA_LANG_ZH;

int theme_index(void)
{
    return g_theme_index;
}

void theme_set(int index)
{
    if (index >= 0 && index < YIA_THEME_COUNT)
    {
        g_theme_index = index;
    }
}

int theme_cycle(void)
{
    g_theme_index = (g_theme_index + 1) % YIA_THEME_COUNT;
    return g_theme_index;
}

const char* theme_name(void)
{
    return g_themes[g_theme_index].name;
}

int theme_count(void)
{
    return YIA_THEME_COUNT;
}

const char* theme_name_at(int index)
{
    if (index < 0 || index >= YIA_THEME_COUNT)
    {
        return "";
    }
    return g_themes[index].name;
}

const float* theme_get_color(int slot)
{
    if (slot < 0)
    {
        slot = 0;
    }
    if (slot >= YIA_COLOR_COUNT)
    {
        slot = YIA_COLOR_COUNT - 1;
    }
    return g_themes[g_theme_index].colors[slot];
}

/* 指定主题（不切换当前主题）的某槽位颜色，UI 预览/色板用 */
const float* theme_get_color_at(int index, int slot)
{
    static const float fallback[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    if (index < 0 || index >= YIA_THEME_COUNT)
    {
        return fallback;
    }
    if (slot < 0)
    {
        slot = 0;
    }
    if (slot >= YIA_COLOR_COUNT)
    {
        slot = YIA_COLOR_COUNT - 1;
    }
    return g_themes[index].colors[slot];
}

int theme_is_light(int index)
{
    /* warm 是唯一深色主题；ink/celadon/dusk/plum/paper 都是浅色纸感 */
    return index >= YIA_THEME_INK && index < YIA_THEME_COUNT;
}

int theme_current_is_light(void)
{
    return theme_is_light(g_theme_index);
}

int theme_lang(void)
{
    return g_lang;
}

void theme_set_lang(int lang)
{
    if (lang >= 0 && lang < YIA_LANG_COUNT)
    {
        g_lang = lang;
    }
}

const char* theme_get_text(const char* key)
{
    if (key == NULL)
    {
        return "";
    }
    for (int i = 0; i < YIA_TEXT_COUNT; i++)
    {
        if (yia_strcmp(g_texts[i].key, key) == 0)
        {
            return g_lang == YIA_LANG_EN ? g_texts[i].en : g_texts[i].zh;
        }
    }
    return key;   /* 未知 key 原样返回，避免插件拿到空指针 */
}

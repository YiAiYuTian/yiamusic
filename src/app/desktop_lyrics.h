#ifndef YIA_DESKTOP_LYRICS_H
#define YIA_DESKTOP_LYRICS_H

struct app_context_s;

/* 桌面歌词：独立透明置顶窗口（Win32 分层窗口 + SDL3_ttf 栅格化）。
 * 与主渲染管线完全独立（低耦合）：tick 每帧调用、内部 250ms 节流，
 * 仅当歌词行变化时重渲染并 UpdateLayeredWindow。 */

struct desktop_lyrics_s* desktop_lyrics_create(const char* font_path);
void desktop_lyrics_destroy(struct desktop_lyrics_s* dl);
void desktop_lyrics_set_visible(struct desktop_lyrics_s* dl, int visible);
int desktop_lyrics_visible(const struct desktop_lyrics_s* dl);
/* 样式：当前行字号 20..48、背景不透明度 0.2..1.0（实时生效） */
void desktop_lyrics_set_style(struct desktop_lyrics_s* dl, float font_size, float opacity);
/* 每帧调用：拉取当前歌词行，变化时重绘（内部节流） */
void desktop_lyrics_tick(struct desktop_lyrics_s* dl, struct app_context_s* app);

#endif /* YIA_DESKTOP_LYRICS_H */

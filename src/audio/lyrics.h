#ifndef YIA_LYRICS_H
#define YIA_LYRICS_H

/*
 * 歌词模块：解析与音频同名的 .lrc 副档文件（如 "歌.mp3" -> "歌.lrc"）。
 * 支持：UTF-8 / UTF-16 BOM 自动转换、一行多时间戳、[offset:毫秒] 全局偏移、
 * 忽略 [ti:][ar:] 等非时间标签。时间戳格式 mm:ss / mm:ss.xx / mm:ss.xxx。
 */

struct lyrics_s;

/* 加载与音频文件同目录、同主名的 .lrc；不存在或解析为空时返回 NULL */
struct lyrics_s* lyrics_load(const char* audio_path);

void lyrics_destroy(struct lyrics_s* lyrics);

int lyrics_line_count(const struct lyrics_s* lyrics);
double lyrics_line_time(const struct lyrics_s* lyrics, int index);
const char* lyrics_line_text(const struct lyrics_s* lyrics, int index);
int lyrics_word_count(const struct lyrics_s* lyrics, int index);
double lyrics_word_time(const struct lyrics_s* lyrics, int index, int word);
const char* lyrics_word_text(const struct lyrics_s* lyrics, int index, int word);

/* 二分查找：播放位置对应的当前行索引；尚未唱到第一行时返回 -1 */
int lyrics_find_line(const struct lyrics_s* lyrics, double position);

#endif /* YIA_LYRICS_H */

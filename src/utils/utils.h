#ifndef YIA_UTILS_H
#define YIA_UTILS_H

#include <SDL3/SDL.h>

/*
 * 工具函数：UTF-8 字符串处理、目录扫描、时间格式化、路径处理。
 * 所有字符串一律按 UTF-8 处理（配合 MSVC /utf-8）。
 */

#define YIA_UTILS_MAX_PATH 1024

/* 返回 UTF-8 首字符的编码长度（1~4），非法序列返回 1 */

/* 解码下一个码点并推进游标；非法序列返回 U+FFFD 并前进 1 字节 */
Uint32 utils_utf8_next(const char** cursor);

/* UTF-8 字符个数（按码点统计） */
int utils_utf8_length(const char* text);

/* 按字符数截断 UTF-8（不会从多字节序列中间切断），结果写入 dst */
void utils_utf8_prefix(const char* src, int max_chars, char* dst, int dst_size);

/* 秒数格式化为 "m:ss" 或 "h:mm:ss" */
void utils_format_time(double seconds, char* buffer, int buffer_size);

/* 同上，但返回内部轮换静态缓冲（4 槽轮换，仅主线程 UI 使用） */
const char* utils_format_time_buffer(double seconds);

/* 提取文件名并去掉扩展名（同时接受 / 与 \ 分隔） */
void utils_basename_no_ext(const char* path, char* buffer, int buffer_size);

/* 判断路径是否为支持的音频文件（按扩展名，大小写不敏感） */
int utils_path_is_audio(const char* path);
/* 是否 http:// 或 https:// 开头（网络流识别） */
int utils_is_url(const char* path);
/* 追加一个路径到列表：URL 直接加入，本地路径走 utils_scan_path */
int utils_scan_add_path(const char* path, char*** out_paths, int* out_count);

/* ---------- CUE sheet ---------- */

struct cue_track_s
{
    char file[YIA_UTILS_MAX_PATH];  /* FILE 行引号内原始文本（相对路径） */
    char title[192];
    char performer[192];
    double offset;                  /* INDEX 01 起始秒（mm:ss:ff，帧率 75） */
};

/* 解析 .cue：每 TRACK 一条记录；失败返回 -1，out 由调用方 yia_free */
int utils_cue_parse(const char* cue_path, struct cue_track_s** out, int* out_count);
/* 是否 .cue 扩展名（不区分大小写） */
int utils_path_is_cue(const char* path);

/* 判断路径是否为 m3u8 播放列表文件（按扩展名，大小写不敏感） */
int utils_path_is_m3u8(const char* path);

/* 释放路径列表 */
void utils_free_path_list(char** paths, int count);

/*
 * 扫描一个路径（音频文件或目录），把找到的音频文件（UTF-8 绝对/原样路径）
 * 追加进 *out_paths（realloc 扩容），返回本次新增数量。
 */
int utils_scan_path(const char* path, char*** out_paths, int* out_count);

/* 拼接目录与文件名，处理末尾分隔符 */
void utils_join_path(const char* directory, const char* name, char* buffer, int buffer_size);

/* 是否为已存在的目录（不存在 / 空串 / 是文件 → 0） */
int utils_is_directory(const char* path);

/* 单调递增秒数（用于动画计时） */
double utils_monotonic_seconds(void);

/* 完整 UTF-8 合法性校验（非法序列返回 0；GBK 编码的中文通常在此暴露） */
int utils_utf8_valid(const char* text);

/* GBK -> UTF-8（Windows 用 CP936；成功返回 yia_malloc 缓冲，失败返回 NULL） */
char* utils_gbk_to_utf8(const char* text);

#endif /* YIA_UTILS_H */

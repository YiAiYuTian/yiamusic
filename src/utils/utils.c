#include "utils/utils.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#include "utils/logger.h"
#include "utils/memory.h"

#include <SDL3/SDL_filesystem.h>

/* 支持的音频扩展名（FFmpeg 可解码） */
static const char* const audio_extensions[] =
{
    ".mp3", ".flac", ".wav", ".ogg", ".m4a", ".aac", ".opus", ".wma"
};

#define AUDIO_EXTENSION_COUNT ((int)(sizeof(audio_extensions) / sizeof(audio_extensions[0])))

static int utils_utf8_char_length(const char* text)
{
    unsigned char first = (unsigned char)text[0];

    if (first < 0x80)
    {
        return 1;
    }
    if ((first & 0xE0) == 0xC0 && (first & 0xFE) != 0xC0)
    {
        return 2;
    }
    if ((first & 0xF0) == 0xE0)
    {
        return 3;
    }
    if ((first & 0xF8) == 0xF0)
    {
        return 4;
    }
    return 1;
}

Uint32 utils_utf8_next(const char** cursor)
{
    const unsigned char* text = (const unsigned char*)*cursor;
    Uint32 codepoint = 0x0000FFFD;
    int length = utils_utf8_char_length(*cursor);

    if (length == 1)
    {
        codepoint = text[0];
    }
    else if (length == 2 && (text[1] & 0xC0) == 0x80)
    {
        codepoint = ((Uint32)(text[0] & 0x1F) << 6) | (Uint32)(text[1] & 0x3F);
    }
    else if (length == 3 && (text[1] & 0xC0) == 0x80 && (text[2] & 0xC0) == 0x80)
    {
        codepoint = ((Uint32)(text[0] & 0x0F) << 12) | ((Uint32)(text[1] & 0x3F) << 6) | (Uint32)(text[2] & 0x3F);
    }
    else if (length == 4 && (text[1] & 0xC0) == 0x80 && (text[2] & 0xC0) == 0x80 && (text[3] & 0xC0) == 0x80)
    {
        codepoint = ((Uint32)(text[0] & 0x07) << 18) | ((Uint32)(text[1] & 0x3F) << 12) |
                    ((Uint32)(text[2] & 0x3F) << 6) | (Uint32)(text[3] & 0x3F);
    }
    else
    {
        length = 1;
    }

    *cursor += length;
    return codepoint;
}

int utils_utf8_length(const char* text)
{
    int count = 0;
    const char* cursor = text;

    while (*cursor != '\0')
    {
        utils_utf8_next(&cursor);
        count++;
    }
    return count;
}

void utils_utf8_prefix(const char* src, int max_chars, char* dst, int dst_size)
{
    const char* cursor = src;
    int chars = 0;
    int used = 0;

    while (*cursor != '\0' && chars < max_chars)
    {
        int length = utils_utf8_char_length(cursor);
        if (used + length >= dst_size)
        {
            break;
        }
        SDL_memcpy(dst + used, cursor, (size_t)length);
        used += length;
        cursor += length;
        chars++;
    }
    dst[used] = '\0';
}

void utils_format_time(double seconds, char* buffer, int buffer_size)
{
    if (seconds < 0.0)
    {
        seconds = 0.0;
    }

    int total = (int)(seconds + 0.5);
    int hours = total / 3600;
    int minutes = (total % 3600) / 60;
    int secs = total % 60;

    if (hours > 0)
    {
        SDL_snprintf(buffer, (size_t)buffer_size, "%d:%02d:%02d", hours, minutes, secs);
    }
    else
    {
        SDL_snprintf(buffer, (size_t)buffer_size, "%d:%02d", minutes, secs);
    }
}

const char* utils_format_time_buffer(double seconds)
{
    static char slots[4][16];
    static int next_slot = 0;

    next_slot = (next_slot + 1) % 4;
    utils_format_time(seconds, slots[next_slot], sizeof(slots[next_slot]));
    return slots[next_slot];
}

void utils_basename_no_ext(const char* path, char* buffer, int buffer_size)
{
    const char* base = path;
    const char* cursor = path;

    while (*cursor != '\0')
    {
        if (*cursor == '/' || *cursor == '\\')
        {
            base = cursor + 1;
        }
        cursor++;
    }

    int length = (int)SDL_strlen(base);
    int cut = length;
    int i;

    for (i = length - 1; i >= 0; i--)
    {
        if (base[i] == '.')
        {
            cut = i;
            break;
        }
    }

    if (cut >= buffer_size)
    {
        cut = buffer_size - 1;
    }
    SDL_memcpy(buffer, base, (size_t)cut);
    buffer[cut] = '\0';
}

int utils_path_is_audio(const char* path)
{
    int length = (int)SDL_strlen(path);
    if (length < 4)
    {
        return 0;
    }

    for (int i = 0; i < AUDIO_EXTENSION_COUNT; i++)
    {
        int ext_length = (int)SDL_strlen(audio_extensions[i]);
        if (length >= ext_length && SDL_strcasecmp(path + length - ext_length, audio_extensions[i]) == 0)
        {
            return 1;
        }
    }
    return 0;
}

int utils_path_is_m3u8(const char* path)
{
    if (path == NULL)
    {
        return 0;
    }
    int length = (int)SDL_strlen(path);
    return length >= 5 && SDL_strcasecmp(path + length - 5, ".m3u8") == 0;
}

void utils_free_path_list(char** paths, int count)
{
    if (paths == NULL)
    {
        return;
    }
    for (int i = 0; i < count; i++)
    {
        yia_free(paths[i]);
    }
    yia_free(paths);
}

void utils_join_path(const char* directory, const char* name, char* buffer, int buffer_size)
{
    int length = (int)SDL_strlen(directory);

    if (length > 0 && directory[length - 1] != '/' && directory[length - 1] != '\\')
    {
        SDL_snprintf(buffer, (size_t)buffer_size, "%s/%s", directory, name);
    }
    else
    {
        SDL_snprintf(buffer, (size_t)buffer_size, "%s%s", directory, name);
    }
}

/* 列表中是否已存在同一路径 */
static int path_list_contains(char** paths, int count, const char* path)
{
    for (int i = 0; i < count; i++)
    {
        if (SDL_strcmp(paths[i], path) == 0)
        {
            return 1;
        }
    }
    return 0;
}

/* 把一个路径追加到列表（yia_realloc 扩容） */
static int append_path(char*** out_paths, int* out_count, const char* path)
{
    char* copy = yia_strdup(path);
    if (copy == NULL)
    {
        return -1;
    }

    char** grown = (char**)yia_realloc(*out_paths, (size_t)(*out_count + 1) * sizeof(char*));
    if (grown == NULL)
    {
        yia_free(copy);
        return -1;
    }

    *out_paths = grown;
    (*out_paths)[*out_count] = copy;
    (*out_count)++;
    return 0;
}

int utils_is_url(const char* path)
{
    if (path == NULL || path[0] == '\0')
    {
        return 0;
    }
    return (SDL_strncasecmp(path, "http://", 7) == 0 ||
            SDL_strncasecmp(path, "https://", 8) == 0);
}

/* 追加一个路径到列表：URL 直接加入，本地路径走 utils_scan_path */
int utils_scan_add_path(const char* path, char*** out_paths, int* out_count)
{
    if (utils_is_url(path))
    {
        return append_path(out_paths, out_count, path);
    }
    return utils_scan_path(path, out_paths, out_count);
}

/* 取引号字符串（"xxx"）；成功返回引号内内容拷贝到 buffer，失败返回 0 */
static int cue_quoted(const char* line, const char* marker, char* buffer, int buffer_size)
{
    const char* hit = SDL_strstr(line, marker);
    if (hit == NULL)
    {
        return 0;
    }
    hit += SDL_strlen(marker);
    while (*hit == ' ' || *hit == '\t')
    {
        hit++;
    }
    if (*hit != '"')
    {
        return 0;
    }
    hit++;
    const char* end = SDL_strchr(hit, '"');
    if (end == NULL)
    {
        return 0;
    }
    int length = (int)(end - hit);
    if (length >= buffer_size)
    {
        length = buffer_size - 1;
    }
    SDL_memcpy(buffer, hit, (size_t)length);
    buffer[length] = '\0';
    return 1;
}

/* "INDEX 01 mm:ss:ff" -> 秒；失败返回 0（并输出 0） */
static double cue_index_seconds(const char* line)
{
    const char* hit = SDL_strstr(line, "INDEX 01");
    if (hit == NULL)
    {
        return 0.0;
    }
    int minute = 0, second = 0, frame = 0;
    if (SDL_sscanf(hit + 8, "%d:%d:%d", &minute, &second, &frame) >= 2)
    {
        return (double)minute * 60.0 + (double)second + (double)frame / 75.0;
    }
    return 0.0;
}

int utils_path_is_cue(const char* path)
{
    int length = (int)SDL_strlen(path);
    if (length < 4)
    {
        return 0;
    }
    return (SDL_strcasecmp(path + length - 4, ".cue") == 0);
}

int utils_cue_parse(const char* cue_path, struct cue_track_s** out, int* out_count)
{
    if (out != NULL)
    {
        *out = NULL;
    }
    if (out_count != NULL)
    {
        *out_count = 0;
    }
    if (cue_path == NULL || out == NULL || out_count == NULL)
    {
        return -1;
    }

    SDL_IOStream* io = SDL_IOFromFile(cue_path, "rb");
    if (io == NULL)
    {
        LOG_ERROR("utils: 无法打开 CUE %s: %s", cue_path, SDL_GetError());
        return -1;
    }
    Sint64 file_size = SDL_GetIOSize(io);
    if (file_size <= 0 || file_size > 4 * 1024 * 1024)
    {
        SDL_CloseIO(io);
        return -1;
    }
    char* buffer = (char*)yia_malloc((size_t)file_size + 1);
    if (buffer == NULL)
    {
        SDL_CloseIO(io);
        return -1;
    }
    size_t read_bytes = SDL_ReadIO(io, buffer, (size_t)file_size);
    SDL_CloseIO(io);
    buffer[read_bytes] = '\0';

    struct cue_track_s* tracks = NULL;
    int track_count = 0;
    int track_capacity = 0;
    char current_file[YIA_UTILS_MAX_PATH] = "";
    int current_index = -1;   /* tracks 中"正在构建"的轨道 */
    int active = 0;           /* 当前 TRACK 是否已见到 INDEX 01 */

    char* line = buffer;
    while (line != NULL && *line != '\0')
    {
        char* next = SDL_strchr(line, '\n');
        if (next != NULL)
        {
            *next = '\0';
            next++;
        }
        int length = (int)SDL_strlen(line);
        while (length > 0 && (line[length - 1] == '\r' || line[length - 1] == ' ' ||
                              line[length - 1] == '\t'))
        {
            line[--length] = '\0';
        }

        if (length > 0)
        {
            /* CUE 里 TRACK/INDEX 常带缩进：跳过行首空白再匹配关键字 */
            const char* content = line;
            while (*content == ' ' || *content == '\t')
            {
                content++;
            }

            if (SDL_strncasecmp(content, "FILE", 4) == 0)
            {
                if (cue_quoted(content, "FILE", current_file, sizeof(current_file)) == 0)
                {
                    current_file[0] = '\0';
                }
            }
            else if (SDL_strncasecmp(content, "TRACK", 5) == 0)
            {
                if (track_count >= track_capacity)
                {
                    int new_capacity = track_capacity == 0 ? 8 : track_capacity * 2;
                    struct cue_track_s* grown = (struct cue_track_s*)yia_realloc(
                        tracks, (size_t)new_capacity * sizeof(struct cue_track_s));
                    if (grown == NULL)
                    {
                        break;
                    }
                    tracks = grown;
                    track_capacity = new_capacity;
                }
                SDL_zero(tracks[track_count]);
                SDL_strlcpy(tracks[track_count].file, current_file,
                            sizeof(tracks[track_count].file));
                tracks[track_count].offset = 0.0;
                current_index = track_count;
                track_count++;
                active = 0;
            }
            else if (current_index >= 0 && SDL_strncasecmp(content, "TITLE", 5) == 0)
            {
                char title[192];
                if (cue_quoted(content, "TITLE", title, sizeof(title)))
                {
                    SDL_strlcpy(tracks[current_index].title, title,
                                sizeof(tracks[current_index].title));
                }
            }
            else if (current_index >= 0 && SDL_strncasecmp(content, "PERFORMER", 9) == 0)
            {
                char performer[192];
                if (cue_quoted(content, "PERFORMER", performer, sizeof(performer)))
                {
                    SDL_strlcpy(tracks[current_index].performer, performer,
                                sizeof(tracks[current_index].performer));
                }
            }
            else if (current_index >= 0 && SDL_strncasecmp(content, "INDEX", 5) == 0)
            {
                double seconds = cue_index_seconds(content);
                if (!active && seconds > 0.0)
                {
                    tracks[current_index].offset = seconds;
                    active = 1;
                }
            }
        }
        line = next;
    }
    SDL_free(buffer);

    if (track_count == 0)
    {
        yia_free(tracks);
        return -1;
    }
    *out = tracks;
    *out_count = track_count;
    return 0;
}

/* ---------- 路径去重（开放寻址哈希集合） ---------- */

/* FNV-1a 哈希（路径字符串） */
static Uint32 path_hash(const char* text)
{
    Uint32 hash = 2166136261u;
    while (*text != '\0')
    {
        hash ^= (unsigned char)*text++;
        hash *= 16777619u;
    }
    return hash;
}

/* 开放寻址集合：slot 为 NULL 表示空；元素指向调用方持有的字符串副本 */
struct path_set_s
{
    char** slots;
    int mask;   /* capacity - 1 */
};

/* 已存在返回 1；否则写入 slot 并返回 0（容量按 load ≤ 0.5 预留，不会写满） */
static int path_set_add(struct path_set_s* set, const char* path)
{
    Uint32 index = path_hash(path) & (Uint32)set->mask;
    for (int probe = 0; probe <= set->mask; probe++)
    {
        int slot = (int)((index + (Uint32)probe) & (Uint32)set->mask);
        if (set->slots[slot] == NULL)
        {
            set->slots[slot] = (char*)path;
            return 0;
        }
        if (SDL_strcmp(set->slots[slot], path) == 0)
        {
            return 1;
        }
    }
    return 1;   /* 理论不可达（load ≤ 0.5） */
}

int utils_is_directory(const char* path)
{
    if (path == NULL || path[0] == '\0')
    {
        return 0;
    }
    SDL_PathInfo info;
    SDL_zero(info);
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
}

int utils_scan_path(const char* path, char*** out_paths, int* out_count)
{
    int added = 0;

    if (path == NULL || path[0] == '\0')
    {
        return 0;
    }

    /* 相对路径转绝对（FFmpeg 文件协议对带非 ASCII 的相对路径不可靠） */
    char absolute[YIA_UTILS_MAX_PATH];
    if (path[0] != '\0' && path[1] != ':' && path[0] != '/' && path[0] != '\\')
    {
        char* current_directory = SDL_GetCurrentDirectory();
        if (current_directory != NULL)
        {
            utils_join_path(current_directory, path, absolute, sizeof(absolute));
            SDL_free(current_directory);
            path = absolute;
        }
    }

    if (utils_path_is_audio(path))
    {
        if (append_path(out_paths, out_count, path) == 0)
        {
            added++;
        }
        return added;
    }

    /* 目录不存在或不可读：SDL_GlobDirectory 会失败并打日志 */
    SDL_PathInfo path_info;
    SDL_zero(path_info);
    if (!SDL_GetPathInfo(path, &path_info) || path_info.type != SDL_PATHTYPE_DIRECTORY)
    {
        LOG_ERROR("utils: 目录不存在，跳过扫描: %s", path);

        return 0;
    }

    /* 目录：单次枚举 + 代码内按扩展名过滤（避免每个扩展名各枚举一遍） */
    int count = 0;
    char** names = SDL_GlobDirectory(path, "*", 0, &count);
    if (names == NULL)
    {
        LOG_ERROR("utils: 扫描 %s 失败: %s", path, SDL_GetError());

        return 0;
    }

    /* 哈希集合去重 + 一次性预分配：
     * 原实现每项 O(n) 线性扫描 + 单元素 realloc，数千文件时 O(n^2) 且反复拷贝；
     * 现按 (已有 + 本次枚举) 预分配容量，去重降为期望 O(1)。 */
    int existing = *out_count;
    int capacity = 8;
    while (capacity < (existing + count) * 2)
    {
        capacity *= 2;
    }
    char** slots = (char**)yia_calloc((size_t)capacity, sizeof(char*));
    int grown_ok = 0;
    if (slots != NULL && count > 0)
    {
        char** grown = (char**)yia_realloc(*out_paths, (size_t)(existing + count) * sizeof(char*));
        if (grown != NULL)
        {
            *out_paths = grown;
            grown_ok = 1;
        }
    }

    if (slots != NULL && grown_ok)
    {
        struct path_set_s set;
        set.slots = slots;
        set.mask = capacity - 1;

        for (int i = 0; i < existing; i++)
        {
            path_set_add(&set, (*out_paths)[i]);
        }

        for (int n = 0; n < count; n++)
        {
            if (!utils_path_is_audio(names[n]))
            {
                continue;
            }
            char full[YIA_UTILS_MAX_PATH];
            utils_join_path(path, names[n], full, sizeof(full));

            char* copy = yia_strdup(full);
            if (copy == NULL)
            {
                continue;
            }
            if (path_set_add(&set, copy))
            {
                yia_free(copy);   /* 已存在，去重 */
                continue;
            }
            (*out_paths)[*out_count] = copy;
            (*out_count)++;
            added++;
        }
    }
    else
    {
        /* 极端内存不足（集合或预分配失败）：回退到线性去重 + 逐项追加（原实现）。
           注意：直接写路径仅当数组已扩容到 (existing + count) 才允许，
           grown_ok == 0 时数组容量仍是 existing，禁止下标写入。 */
        if (slots != NULL)
        {
            yia_free(slots);
            slots = NULL;
        }
        for (int n = 0; n < count; n++)
        {
            if (!utils_path_is_audio(names[n]))
            {
                continue;
            }
            char full[YIA_UTILS_MAX_PATH];
            utils_join_path(path, names[n], full, sizeof(full));

            if (!path_list_contains(*out_paths, *out_count, full) &&
                append_path(out_paths, out_count, full) == 0)
            {
                added++;
            }
        }
    }

    if (slots != NULL)
    {
        yia_free(slots);
    }

    SDL_free(names);

    return added;
}

double utils_monotonic_seconds(void)
{
    static Uint64 frequency = 0;

    if (frequency == 0)
    {
        frequency = SDL_GetPerformanceFrequency();
    }
    return (double)SDL_GetPerformanceCounter() / (double)frequency;
}

int utils_utf8_valid(const char* text)
{
    const unsigned char* cursor = (const unsigned char*)text;

    if (text == NULL)
    {
        return 0;
    }
    while (*cursor != 0)
    {
        int length;

        if (cursor[0] < 0x80)
        {
            cursor += 1;
            continue;
        }
        if ((cursor[0] & 0xE0) == 0xC0)
        {
            length = 2;
        }
        else if ((cursor[0] & 0xF0) == 0xE0)
        {
            length = 3;
        }
        else if ((cursor[0] & 0xF8) == 0xF0)
        {
            length = 4;
        }
        else
        {
            return 0;
        }
        for (int i = 1; i < length; i++)
        {
            if ((cursor[i] & 0xC0) != 0x80)
            {
                return 0;
            }
        }
        /* 排除过长编码 / 代理区 / 超 U+10FFFF */
        if ((length == 2 && cursor[0] < 0xC2) ||
            (length == 3 && cursor[0] == 0xE0 && cursor[1] < 0xA0) ||
            (length == 3 && cursor[0] == 0xED && cursor[1] >= 0xA0) ||
            (length == 4 && cursor[0] == 0xF0 && cursor[1] < 0x90) ||
            (length == 4 && cursor[0] > 0xF4) ||
            (length == 4 && cursor[0] == 0xF4 && cursor[1] > 0x8F))
        {
            return 0;
        }
        cursor += length;
    }
    return 1;
}

char* utils_gbk_to_utf8(const char* text)
{
    if (text == NULL)
    {
        return NULL;
    }

#ifdef _WIN32
    int text_length = (int)strlen(text);
    int wide_length = MultiByteToWideChar(936, 0, text, text_length, NULL, 0);
    if (wide_length <= 0)
    {
        return NULL;
    }
    wchar_t* wide = (wchar_t*)yia_malloc((size_t)wide_length * sizeof(wchar_t));
    if (wide == NULL)
    {
        return NULL;
    }
    MultiByteToWideChar(936, 0, text, text_length, wide, wide_length);

    int utf8_length = WideCharToMultiByte(CP_UTF8, 0, wide, wide_length, NULL, 0, NULL, NULL);
    if (utf8_length <= 0)
    {
        yia_free(wide);
        return NULL;
    }
    char* utf8 = (char*)yia_malloc((size_t)utf8_length + 1);
    if (utf8 == NULL)
    {
        yia_free(wide);
        return NULL;
    }
    WideCharToMultiByte(CP_UTF8, 0, wide, wide_length, utf8, utf8_length, NULL, NULL);
    utf8[utf8_length] = 0;

    yia_free(wide);
    return utf8;
#else
    return NULL;
#endif
}

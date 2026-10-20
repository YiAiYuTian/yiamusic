#include "audio/lyrics.h"
#include "utils/std.h"
#include "utils/array.h"
#include "utils/utils.h"
#include "utils/memory.h"
#include "utils/logger.h"

#include <SDL3/SDL.h>
#include <stdlib.h>

struct lyrics_word_s
{
    double time;
    char* text;
};

struct lyrics_line_s
{
    double time;
    char* text;
    struct lyrics_word_s* words;
    int word_count;
};

struct lyrics_s
{
    yia_array_t lines;   /* struct lyrics_line_s */
};

#define LYRICS_LINES(l) ((struct lyrics_line_s*)yia_array_data(&(l)->lines))
#define LYRICS_COUNT(l) yia_array_count(&(l)->lines)

/* ---------- 编码处理 ---------- */

/* UTF-16 (BOM) 转 UTF-8；失败或无 BOM 时返回 NULL */
static char* convert_utf16_to_utf8(const Uint8* data, size_t size)
{
    const char* from_code = NULL;
    const char* text = (const char*)data + 2;
    size_t text_size = size - 2;

    if (size >= 2 && data[0] == 0xFF && data[1] == 0xFE)
    {
        from_code = "UTF-16LE";
    }
    else if (size >= 2 && data[0] == 0xFE && data[1] == 0xFF)
    {
        from_code = "UTF-16BE";
    }
    else
    {
        return NULL;
    }

    return SDL_iconv_string("UTF-8", from_code, text, text_size);
}

/* ---------- 时间戳解析 ---------- */

/* 解析 "[mm:ss]" / "[mm:ss.xx]" / "[mm:ss.xxx]"，成功时返回秒数并输出消费长度 */
static int parse_time_stamp(const char* text, double* out_seconds, int* out_consumed)
{
    if (text[0] != '[')
    {
        return 0;
    }

    int minutes = 0;
    int seconds = 0;
    int fraction_digits = 0;
    int fraction_value = 0;
    int i = 1;

    /* 分钟（上限 4 位，防畸形文件累加溢出） */
    while (text[i] >= '0' && text[i] <= '9')
    {
        if (i > 4)
        {
            return 0;   /* 超过 4 位分钟数：畸形时间戳 */
        }
        minutes = minutes * 10 + (text[i] - '0');
        i++;
    }
    if (i == 1 || text[i] != ':')
    {
        return 0;
    }
    i++;

    /* 秒 */
    int digit_start = i;
    while (text[i] >= '0' && text[i] <= '9')
    {
        seconds = seconds * 10 + (text[i] - '0');
        i++;
    }
    if (i == digit_start || i - digit_start > 2)
    {
        return 0;
    }

    /* 小数部分（可选） */
    if (text[i] == '.' || text[i] == ':')
    {
        i++;
        while (text[i] >= '0' && text[i] <= '9' && fraction_digits < 3)
        {
            fraction_value = fraction_value * 10 + (text[i] - '0');
            fraction_digits++;
            i++;
        }
        /* 超过三位或缺失数字都不严谨，按原样忽略剩余 */
        while (text[i] >= '0' && text[i] <= '9')
        {
            i++;
        }
    }

    if (text[i] != ']')
    {
        return 0;
    }

    double value = (double)(minutes * 60 + seconds);
    if (fraction_digits > 0)
    {
        double scale = 1.0;
        for (int k = 0; k < fraction_digits; k++)
        {
            scale *= 10.0;
        }
        value += (double)fraction_value / scale;
    }

    *out_seconds = value;
    *out_consumed = i + 1;
    return 1;
}

/* 判断括号段是否为 [offset:...] 标签，是则输出毫秒偏移 */
static int parse_offset_tag(const char* text, int length, double* out_offset_ms)
{
    if (length < 9 || yia_strncasecmp(text, "[offset:", 8) != 0 || text[length - 1] != ']')
    {
        return 0;
    }

    char value[24];
    int value_length = length - 8 - 1;
    if (value_length <= 0 || value_length >= (int)sizeof(value))
    {
        return 0;
    }
    yia_memcpy(value, text + 8, (size_t)value_length);
    value[value_length] = '\0';

    *out_offset_ms = SDL_atof(value);
    return 1;
}

/* ---------- 行收集 ---------- */

static void trim_spaces(const char** text, int* length)
{
    while (*length > 0 && ((*text)[0] == ' ' || (*text)[0] == '\t'))
    {
        (*text)++;
        (*length)--;
    }
    while (*length > 0 && ((*text)[*length - 1] == ' ' || (*text)[*length - 1] == '\t'))
    {
        (*length)--;
    }
}

/* 剥离增强格式词级标签 <mm:ss...>（A2 扩展），就地净化文本 */
static int strip_word_tags_inplace(char* text, int length)
{
    int out_length = 0;
    int i = 0;

    while (i < length)
    {
        /* 剥离增强格式词级标签 <mm:ss...>（A2 扩展） */
        if (text[i] == '<')
        {
            int close = i;
            while (close < length && text[close] != '>')
            {
                close++;
            }
            if (close < length && close > i &&
                text[i + 1] >= '0' && text[i + 1] <= '9')
            {
                i = close + 1;   /* <数字...> 视为词级时间戳，跳过 */
                continue;
            }
        }

        /* 解码 HTML 数字实体 &#dddd;（部分转换工具输出此格式） */
        if (text[i] == '&' && i + 2 < length && text[i + 1] == '#')
        {
            int j = i + 2;
            unsigned int code = 0;
            int digits = 0;

            while (j < length && text[j] >= '0' && text[j] <= '9' && digits < 7)
            {
                code = code * 10u + (unsigned int)(text[j] - '0');
                digits++;
                j++;
            }
            if (digits > 0 && j < length && text[j] == ';' && code >= 32u && code <= 0x10FFFFu)
            {
                /* 码点转 UTF-8 */
                if (code < 0x80u)
                {
                    text[out_length++] = (char)code;
                }
                else if (code < 0x800u)
                {
                    text[out_length++] = (char)(0xC0u | (code >> 6));
                    text[out_length++] = (char)(0x80u | (code & 0x3Fu));
                }
                else if (code < 0x10000u)
                {
                    text[out_length++] = (char)(0xE0u | (code >> 12));
                    text[out_length++] = (char)(0x80u | ((code >> 6) & 0x3Fu));
                    text[out_length++] = (char)(0x80u | (code & 0x3Fu));
                }
                else
                {
                    text[out_length++] = (char)(0xF0u | (code >> 18));
                    text[out_length++] = (char)(0x80u | ((code >> 12) & 0x3Fu));
                    text[out_length++] = (char)(0x80u | ((code >> 6) & 0x3Fu));
                    text[out_length++] = (char)(0x80u | (code & 0x3Fu));
                }
                i = j + 1;
                continue;
            }
        }

        text[out_length++] = text[i];
        i++;
    }
    text[out_length] = '\0';
    return out_length;
}

/* 解析增强 LRC 的 <mm:ss.xxx> 词级时间戳 */
static int parse_angle_time(const char* text, int length, double* out_seconds)
{
    if (length < 3 || length >= 64 || text[0] != '<' || text[length - 1] != '>')
    {
        return 0;
    }
    char buffer[64];
    yia_memcpy(buffer, text, (size_t)length);
    buffer[0] = '[';
    buffer[length - 1] = ']';
    buffer[length] = '\0';
    double seconds = 0.0;
    int consumed = 0;
    if (!parse_time_stamp(buffer, &seconds, &consumed))
    {
        return 0;
    }
    *out_seconds = seconds;
    return 1;
}

/* 从原始正文提取逐词段；返回 clean 文本由 strip_word_tags_inplace 处理。 */
static void parse_word_tags(const char* body, int length,
                            struct lyrics_word_s* words, int* out_count,
                            int capacity)
{
    int count = 0;
    int segment_start = 0;
    double pending_time = -1.0;
    int i = 0;

    while (i < length)
    {
        if (body[i] == '<' && i + 1 < length &&
            body[i + 1] >= '0' && body[i + 1] <= '9')
        {
            int close = i + 1;
            while (close < length && body[close] != '>')
            {
                close++;
            }
            if (close < length)
            {
                double word_time = 0.0;
                if (parse_angle_time(body + i, close - i + 1, &word_time))
                {
                    if (pending_time >= 0.0 && i > segment_start && count < capacity)
                    {
                        int seg_len = i - segment_start;
                        char* copy = (char*)yia_malloc((size_t)seg_len + 1);
                        if (copy != NULL)
                        {
                            yia_memcpy(copy, body + segment_start, (size_t)seg_len);
                            copy[seg_len] = '\0';
                            int clean_len = strip_word_tags_inplace(copy, seg_len);
                            if (clean_len > 0)
                            {
                                words[count].time = pending_time;
                                words[count].text = copy;
                                count++;
                            }
                            else
                            {
                                yia_free(copy);
                            }
                        }
                    }
                    pending_time = word_time;
                    i = close + 1;
                    segment_start = i;
                    continue;
                }
            }
        }
        i++;
    }

    if (pending_time >= 0.0 && segment_start < length && count < capacity)
    {
        int seg_len = length - segment_start;
        char* copy = (char*)yia_malloc((size_t)seg_len + 1);
        if (copy != NULL)
        {
            yia_memcpy(copy, body + segment_start, (size_t)seg_len);
            copy[seg_len] = '\0';
            int clean_len = strip_word_tags_inplace(copy, seg_len);
            if (clean_len > 0)
            {
                words[count].time = pending_time;
                words[count].text = copy;
                count++;
            }
            else
            {
                yia_free(copy);
            }
        }
    }
    *out_count = count;
}

static void append_line(struct lyrics_s* lyrics, double time, const char* text, int length,
                        const struct lyrics_word_s* words, int word_count)
{
    trim_spaces(&text, &length);

    char* copy = (char*)yia_malloc((size_t)length + 1);
    if (copy == NULL)
    {
        return;
    }
    yia_memcpy(copy, text, (size_t)length);
    copy[length] = '\0';

    struct lyrics_line_s* line = (struct lyrics_line_s*)yia_array_push(&lyrics->lines);
    if (line == NULL)
    {
        yia_free(copy);
        return;
    }

    line->time = time;
    line->text = copy;
    line->words = NULL;
    line->word_count = 0;
    if (word_count > 0)
    {
        line->words = (struct lyrics_word_s*)yia_calloc((size_t)word_count,
                                                       sizeof(struct lyrics_word_s));
        if (line->words != NULL)
        {
            for (int i = 0; i < word_count; i++)
            {
                line->words[i].time = words[i].time;
                line->words[i].text = yia_strdup(words[i].text);
            }
            line->word_count = word_count;
        }
    }
}

/* 按时间排序（插入排序，行数小） */
static void sort_lines(struct lyrics_s* lyrics)
{
    struct lyrics_line_s* lines = LYRICS_LINES(lyrics);
    for (int i = 1; i < LYRICS_COUNT(lyrics); i++)
    {
        struct lyrics_line_s key = lines[i];
        int j = i - 1;
        while (j >= 0 && lines[j].time > key.time)
        {
            lines[j + 1] = lines[j];
            j--;
        }
        lines[j + 1] = key;
    }
}

/* ---------- 公共接口 ---------- */

struct lyrics_s* lyrics_load(const char* audio_path)
{
    if (audio_path == NULL)
    {
        return NULL;
    }

    /* 同目录同名 .lrc */
    char lrc_path[1024];
    yia_strlcpy(lrc_path, audio_path, sizeof(lrc_path));
    int length = (int)yia_strlen(lrc_path);
    while (length > 0 && lrc_path[length - 1] != '.' && lrc_path[length - 1] != '/' && lrc_path[length - 1] != '\\')
    {
        length--;
    }
    if (length <= 0 || length + 4 >= (int)sizeof(lrc_path))
    {
        return NULL;
    }
    yia_strlcpy(lrc_path + length, "lrc", sizeof(lrc_path) - (size_t)length);

    size_t file_size = 0;
    void* raw = yia_load_file(lrc_path, &file_size);
    if (raw == NULL)
    {
        return NULL;
    }

    char* text_utf8 = NULL;
    char* converted = convert_utf16_to_utf8((const Uint8*)raw, file_size);
    if (converted != NULL)
    {
        /* iconv 结果归 SDL 堆：拷入 yia 缓冲统一所有权后立即归还 */
        text_utf8 = yia_strdup(converted);
        yia_free_platform(converted);
    }
    else
    {
        /* UTF-8（跳过 BOM）；无 BOM 且非法 UTF-8 时按 GBK 转换（中文歌词站常见） */
        const Uint8* bytes = (const Uint8*)raw;
        size_t offset = (file_size >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) ? 3 : 0;
        char* raw_text = (char*)yia_malloc(file_size - offset + 1);
        if (raw_text == NULL)
        {
            yia_free_platform(raw);
            return NULL;
        }
        yia_memcpy(raw_text, bytes + offset, file_size - offset);
        raw_text[file_size - offset] = '\0';

        if (utils_utf8_valid(raw_text))
        {
            text_utf8 = raw_text;
        }
        else
        {
            text_utf8 = utils_gbk_to_utf8(raw_text);
            if (text_utf8 != NULL)
            {
                LOG_INFO("lyrics: 歌词非 UTF-8，已按 GBK 转换");
            }
            else
            {
                text_utf8 = raw_text;   /* 转不了就原样尽力显示 */
            }
            if (text_utf8 != raw_text)
            {
                yia_free(raw_text);
            }
        }
    }
    yia_free_platform(raw);

    struct lyrics_s* lyrics = (struct lyrics_s*)yia_calloc(1, sizeof(struct lyrics_s));
    if (lyrics == NULL)
    {
        yia_free(text_utf8);
        return NULL;
    }
    if (yia_array_init(&lyrics->lines, sizeof(struct lyrics_line_s)) != 0)
    {
        yia_free(lyrics);
        yia_free(text_utf8);
        return NULL;
    }

    double offset_ms = 0.0;
    char* cursor = text_utf8;
    while (cursor != NULL && *cursor != '\0')
    {
        char* line_end = yia_strchr(cursor, '\n');
        int line_length = line_end != NULL ? (int)(line_end - cursor) : (int)yia_strlen(cursor);

        /* 去掉行尾 \r */
        while (line_length > 0 && (cursor[line_length - 1] == '\r' || cursor[line_length - 1] == ' '))
        {
            line_length--;
        }

        const char* body = cursor;
        int body_length = line_length;
        while (body_length > 0 && (body[0] == ' ' || body[0] == '\t'))
        {
            body++;
            body_length--;
        }

        /* 连续解析行首的时间戳/标签 */
        double stamps[16];
        int stamp_count = 0;
        while (body_length > 0 && body[0] == '[')
        {
            double seconds = 0.0;
            int consumed = 0;
            double tag_offset = 0.0;

            int closing = 0;
            while (closing < body_length && body[closing] != ']')
            {
                closing++;
            }
            int tag_length = closing < body_length ? closing + 1 : body_length;

            if (parse_offset_tag(body, tag_length, &tag_offset))
            {
                offset_ms = tag_offset;
            }
            else if (parse_time_stamp(body, &seconds, &consumed))
            {
                if (stamp_count < (int)(sizeof(stamps) / sizeof(stamps[0])))
                {
                    stamps[stamp_count++] = seconds;
                }
            }
            else
            {
                break;   /* [ti:...] 等其他标签或普通文本 */
            }

            body += tag_length;
            body_length -= tag_length;
        }

        trim_spaces(&body, &body_length);
        struct lyrics_word_s words[256];
        int word_count = 0;
        parse_word_tags(body, body_length, words, &word_count, 256);
        body_length = strip_word_tags_inplace((char*)body, body_length);

        for (int s = 0; s < stamp_count; s++)
        {
            append_line(lyrics, stamps[s] + offset_ms / 1000.0, body, body_length,
                        words, word_count);
        }
        for (int w = 0; w < word_count; w++)
        {
            yia_free(words[w].text);
        }

        cursor = line_end != NULL ? line_end + 1 : NULL;
    }

    yia_free(text_utf8);

    if (LYRICS_COUNT(lyrics) == 0)
    {
        yia_array_free(&lyrics->lines);
        yia_free(lyrics);
        return NULL;
    }

    sort_lines(lyrics);
    LOG_INFO("lyrics: 已加载 %s（%d 行）", lrc_path, LYRICS_COUNT(lyrics));

    return lyrics;
}

void lyrics_destroy(struct lyrics_s* lyrics)
{
    if (lyrics == NULL)
    {
        return;
    }
    for (int i = 0; i < LYRICS_COUNT(lyrics); i++)
    {
        yia_free(LYRICS_LINES(lyrics)[i].text);
        for (int w = 0; w < LYRICS_LINES(lyrics)[i].word_count; w++)
        {
            yia_free(LYRICS_LINES(lyrics)[i].words[w].text);
        }
        yia_free(LYRICS_LINES(lyrics)[i].words);
    }
    yia_array_free(&lyrics->lines);
    yia_free(lyrics);
}

int lyrics_line_count(const struct lyrics_s* lyrics)
{
    return lyrics != NULL ? LYRICS_COUNT(lyrics) : 0;
}

double lyrics_line_time(const struct lyrics_s* lyrics, int index)
{
    if (lyrics == NULL || index < 0 || index >= LYRICS_COUNT(lyrics))
    {
        return 0.0;
    }
    return LYRICS_LINES(lyrics)[index].time;
}

const char* lyrics_line_text(const struct lyrics_s* lyrics, int index)
{
    if (lyrics == NULL || index < 0 || index >= LYRICS_COUNT(lyrics))
    {
        return "";
    }
    return LYRICS_LINES(lyrics)[index].text;
}

int lyrics_find_line(const struct lyrics_s* lyrics, double position)
{
    if (lyrics == NULL || LYRICS_COUNT(lyrics) == 0 || position < LYRICS_LINES(lyrics)[0].time)
    {
        return -1;
    }

    int low = 0;
    int high = LYRICS_COUNT(lyrics) - 1;
    int result = 0;
    while (low <= high)
    {
        int mid = (low + high) / 2;
        if (LYRICS_LINES(lyrics)[mid].time <= position)
        {
            result = mid;
            low = mid + 1;
        }
        else
        {
            high = mid - 1;
        }
    }
    return result;
}

int lyrics_word_count(const struct lyrics_s* lyrics, int index)
{
    if (lyrics == NULL || index < 0 || index >= LYRICS_COUNT(lyrics))
    {
        return 0;
    }
    return LYRICS_LINES(lyrics)[index].word_count;
}

double lyrics_word_time(const struct lyrics_s* lyrics, int index, int word)
{
    if (lyrics == NULL || index < 0 || index >= LYRICS_COUNT(lyrics) ||
        word < 0 || word >= LYRICS_LINES(lyrics)[index].word_count)
    {
        return 0.0;
    }
    return LYRICS_LINES(lyrics)[index].words[word].time;
}

const char* lyrics_word_text(const struct lyrics_s* lyrics, int index, int word)
{
    if (lyrics == NULL || index < 0 || index >= LYRICS_COUNT(lyrics) ||
        word < 0 || word >= LYRICS_LINES(lyrics)[index].word_count)
    {
        return "";
    }
    return LYRICS_LINES(lyrics)[index].words[word].text;
}

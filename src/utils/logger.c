#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L   /* localtime_r */
#endif

#include "logger.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdarg.h>

/* 全局最低打印等级（低于该等级的日志在宏层直接丢弃） */
static logger_level_t g_logger_min_level = LOGGER_LEVEL_INFO;

/* 文件输出句柄（logger_set_file_output 打开；NULL = 仅控制台） */
static FILE* g_log_file = NULL;

/* 秒级时间戳缓存：同一秒内的连续日志跳过 localtime + strftime
   TODO(线程安全扩展点): 并发写时此处为良性竞争（最坏重复格式化一次），
   加锁时与输出段共用同一把锁 */
static time_t g_stamp_second = (time_t)-1;
static char g_stamp_text[20];

/* 等级名定宽 5 字符，输出行无需再测长 */
#define LOGGER_LEVEL_COUNT 6

static const char* const g_level_names[LOGGER_LEVEL_COUNT] =
{
    "TRACE", "DEBUG", "INFO ", "WARN ", "ERROR", "FATAL"
};

static const char* const g_err_code_strings[] =
{
    "正常",
    "空指针",
    "内存分配失败",
    "参数非法",
    "文件不存在",
    "文件IO失败",
    "音频设备初始化失败",
    "音频解码失败",
    "不支持的音频格式",
    "音频流结束",
    "缓冲区溢出",
    "权限错误",
    "未知错误"
};

#define ERR_CODE_COUNT ((int)(sizeof(g_err_code_strings) / sizeof(g_err_code_strings[0])))

static void logger_format_stamp(time_t now);
static const char* logger_basename(const char* path);
static int logger_append_text(char* destination, int capacity, const char* text);
static int logger_append_uint(char* destination, int capacity, unsigned int value);

void logger_set_level(logger_level_t level)
{
    if (level >= LOGGER_LEVEL_TRACE && level < LOGGER_LEVEL_COUNT)
    {
        g_logger_min_level = level;
    }
}

logger_level_t logger_get_level(void)
{
    return g_logger_min_level;
}

const char* err_code_get_str(err_code_t code)
{
    if (code >= 0 && code < ERR_CODE_COUNT)
    {
        return g_err_code_strings[code];
    }
    return "未知错误";
}

void logger_write(logger_level_t level, const char* file, int line,
                  const char* func, const char* fmt, ...)
{
    char stamp[20];
    char message[1024];
    char line_text[1536];
    va_list args;
    time_t now;

    if (level < g_logger_min_level || fmt == NULL || file == NULL || func == NULL)
    {
        return;
    }
    if (level >= LOGGER_LEVEL_COUNT)
    {
        level = LOGGER_LEVEL_FATAL;
    }

    now = time(NULL);
    if (now == g_stamp_second)
    {
        memcpy(stamp, g_stamp_text, sizeof(stamp));
    }
    else
    {
        logger_format_stamp(now);
        memcpy(stamp, g_stamp_text, sizeof(stamp));
    }

    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);

    /* 固定骨架直拼整行，单次 fwrite 输出，跳过 fprintf 的格式解析 */
    int used = 0;
    int capacity = (int)sizeof(line_text) - 1;

    line_text[used++] = '[';
    memcpy(line_text + used, stamp, 19);
    used += 19;
    line_text[used++] = ']';
    line_text[used++] = ' ';
    line_text[used++] = '[';
    memcpy(line_text + used, g_level_names[level], 5);
    used += 5;
    line_text[used++] = ']';
    line_text[used++] = ' ';

    used += logger_append_text(line_text + used, capacity - used, logger_basename(file));
    if (used < capacity)
    {
        line_text[used++] = ':';
    }
    used += logger_append_uint(line_text + used, capacity - used, (unsigned int)line);
    if (used < capacity)
    {
        line_text[used++] = '(';
    }
    used += logger_append_text(line_text + used, capacity - used, func);
    if (used + 4 <= capacity)
    {
        memcpy(line_text + used, ") | ", 4);
        used += 4;
    }
    used += logger_append_text(line_text + used, capacity - used, message);
    if (used < capacity)
    {
        line_text[used++] = '\n';
    }

    /* TODO(线程安全扩展点): 与时间戳缓存共用同一把锁，保证整行原子 */
    fwrite(line_text, 1, (size_t)used, stdout);
    if (g_log_file != NULL)
    {
        fwrite(line_text, 1, (size_t)used, g_log_file);
        fflush(g_log_file);
    }
    fflush(stdout);

    if (level == LOGGER_LEVEL_FATAL)
    {
        abort();
    }
}

void logger_set_file_output(const char* path)
{
    if (g_log_file != NULL)
    {
        fclose(g_log_file);
        g_log_file = NULL;
    }
    if (path == NULL || path[0] == '\0')
    {
        return;   /* 关闭文件输出，回到仅控制台 */
    }

    /* 轮转：上一会话日志超过 2MB 时保留一份 .1 备份，避免无限增长 */
    FILE* previous = fopen(path, "rb");
    if (previous != NULL)
    {
        fseek(previous, 0, SEEK_END);
        long previous_size = ftell(previous);
        fclose(previous);
        if (previous_size > 2 * 1024 * 1024)
        {
            char backup[1100];
            snprintf(backup, sizeof(backup), "%s.1", path);
            remove(backup);
            rename(path, backup);
        }
    }

    /* "w" 覆盖式：yiamusic.log 属当前会话日志，进程启动时截断重写 */
#ifdef _WIN32
    if (fopen_s(&g_log_file, path, "w") != 0)
    {
        g_log_file = NULL;
        fprintf(stderr, "logger: 无法打开日志文件 %s\n", path);
    }
#else
    g_log_file = fopen(path, "w");
    if (g_log_file == NULL)
    {
        fprintf(stderr, "logger: 无法打开日志文件 %s\n", path);
    }
#endif
}

/* 格式化 "YYYY-MM-DD HH:MM:SS"（19 字符定宽）到缓存 */
static void logger_format_stamp(time_t now)
{
    struct tm time_info;
    unsigned int numbers[6];

#ifdef _WIN32
    localtime_s(&time_info, &now);
#else
    localtime_r(&now, &time_info);
#endif

    numbers[0] = (unsigned int)time_info.tm_year + 1900u;
    numbers[1] = (unsigned int)time_info.tm_mon + 1u;
    numbers[2] = (unsigned int)time_info.tm_mday;
    numbers[3] = (unsigned int)time_info.tm_hour;
    numbers[4] = (unsigned int)time_info.tm_min;
    numbers[5] = (unsigned int)time_info.tm_sec;

    int used = 0;
    for (int i = 0; i < 6; i++)
    {
        int width = (i == 0) ? 4 : 2;
        char digits[10];
        int count = 0;

        do
        {
            digits[count++] = (char)('0' + (numbers[i] % 10u));
            numbers[i] /= 10u;
        } while (numbers[i] != 0u && count < 10);

        int written = 0;
        for (int position = width - 1; position >= 0; position--)
        {
            if (written < count)
            {
                g_stamp_text[used + position] = digits[written];
                written++;
            }
            else
            {
                g_stamp_text[used + position] = '0';
            }
        }
        used += width;

        if (i == 0)
        {
            g_stamp_text[used++] = '-';
        }
        else if (i == 1)
        {
            g_stamp_text[used++] = '-';
        }
        else if (i == 2)
        {
            g_stamp_text[used++] = ' ';
        }
        else if (i < 5)
        {
            g_stamp_text[used++] = ':';
        }
    }
    g_stamp_text[used] = '\0';
    g_stamp_second = now;
}

static const char* logger_basename(const char* path)
{
    const char* base = path;
    const char* cursor = path;

    if (path == NULL)
    {
        return "";
    }

    /* 反向扫描：文件名在末尾，长路径下比正向全扫更快 */
    while (*cursor != '\0')
    {
        cursor++;
    }
    while (cursor > path && *cursor != '/' && *cursor != '\\')
    {
        cursor--;
    }
    if (*cursor == '/' || *cursor == '\\')
    {
        base = cursor + 1;
    }
    return base;
}

/* 追加文本（cap 限制内），返回写入长度；memchr 零结尾探测避免越界读 */
static int logger_append_text(char* destination, int capacity, const char* text)
{
    const char* terminal;

    if (capacity <= 0)
    {
        return 0;
    }
    terminal = (const char*)memchr(text, '\0', (size_t)capacity);
    if (terminal == NULL)
    {
        memcpy(destination, text, (size_t)capacity);
        return capacity;
    }
    memcpy(destination, text, (size_t)(terminal - text));
    return (int)(terminal - text);
}

static int logger_append_uint(char* destination, int capacity, unsigned int value)
{
    char digits[10];
    int count = 0;
    int written = 0;

    if (capacity <= 0)
    {
        return 0;
    }

    do
    {
        digits[count++] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value != 0u && count < 10);

    while (count > 0 && written < capacity)
    {
        destination[written++] = digits[--count];
    }
    return written;
}

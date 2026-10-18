#ifndef LOGGER_H
#define LOGGER_H

#include <stdint.h>
#include <stdlib.h>

/*
 * 项目级全局错误码体系 + 分级 Logger 日志系统
 * 纯标准库实现，跨平台 MSVC / GCC / Clang，适配主程序 + 插件动态库架构
 *
 * 主程序与插件共用同一套日志：
 * - 主程序编译时定义 YIA_LOGGER_BUILD：logger 函数从 exe 导出
 * - 插件编译时定义 YIA_LOGGER_DLL_IMPORT：logger 函数从 exe 导入，
 *   直接使用 LOG_* / CHECK_* 宏即与宿主共享等级配置与输出流
 * - 两者都不定义（如独立 demo）：普通静态实现
 */

#if defined(_WIN32)
#if defined(YIA_LOGGER_BUILD)
#define YIA_LOGGER_API __declspec(dllexport)
#elif defined(YIA_LOGGER_DLL_IMPORT)
#define YIA_LOGGER_API __declspec(dllimport)
#else
#define YIA_LOGGER_API
#endif
#else
#define YIA_LOGGER_API __attribute__((visibility("default")))
#endif

/* ---------- 日志等级 ---------- */

typedef enum
{
    LOGGER_LEVEL_TRACE = 0,
    LOGGER_LEVEL_DEBUG = 1,
    LOGGER_LEVEL_INFO = 2,
    LOGGER_LEVEL_WARN = 3,
    LOGGER_LEVEL_ERROR = 4,
    LOGGER_LEVEL_FATAL = 5
} logger_level_t;

/* ---------- 播放器业务错误码 ---------- */

typedef enum
{
    ERR_CODE_OK = 0,                      /* 正常 */
    ERR_CODE_NULL_POINTER,                /* 空指针 */
    ERR_CODE_ALLOC_FAILED,                /* 内存分配失败 */
    ERR_CODE_INVALID_PARAM,               /* 参数非法 */
    ERR_CODE_FILE_NOT_FOUND,              /* 文件不存在 */
    ERR_CODE_FILE_IO,                     /* 文件 IO 失败 */
    ERR_CODE_AUDIO_DEVICE_INIT,           /* 音频设备初始化失败 */
    ERR_CODE_AUDIO_DECODE,                /* 音频解码失败 */
    ERR_CODE_AUDIO_FORMAT_UNSUPPORTED,    /* 不支持的音频格式 */
    ERR_CODE_AUDIO_STREAM_END,            /* 音频流结束 */
    ERR_CODE_BUFFER_OVERFLOW,             /* 缓冲区溢出 */
    ERR_CODE_PERMISSION_DENIED,           /* 权限错误 */
    ERR_CODE_UNKNOWN                      /* 未知错误 */
} err_code_t;

/* ---------- 对外接口 ---------- */

YIA_LOGGER_API void logger_set_level(logger_level_t level);
YIA_LOGGER_API logger_level_t logger_get_level(void);
YIA_LOGGER_API const char* err_code_get_str(err_code_t code);

/* 日志核心输出（LOG_* 宏内部调用，也可直接使用） */
YIA_LOGGER_API void logger_write(logger_level_t level, const char* file, int line,
                  const char* func, const char* fmt, ...);

/* 扩展位：文件日志输出（预留声明，后续实现） */
YIA_LOGGER_API void logger_set_file_output(const char* path);

/* ---------- 日志宏（低于最低等级直接丢弃，零格式化开销） ---------- */

#define LOGGER_LOG(level, fmt, ...) \
    do \
    { \
        if ((level) >= logger_get_level()) \
        { \
            logger_write((level), __FILE__, __LINE__, __func__, fmt, ##__VA_ARGS__); \
        } \
    } while (0)

#define LOG_TRACE(fmt, ...) LOGGER_LOG(LOGGER_LEVEL_TRACE, fmt, ##__VA_ARGS__)
#define LOG_DEBUG(fmt, ...) LOGGER_LOG(LOGGER_LEVEL_DEBUG, fmt, ##__VA_ARGS__)
#define LOG_INFO(fmt, ...) LOGGER_LOG(LOGGER_LEVEL_INFO, fmt, ##__VA_ARGS__)
#define LOG_WARN(fmt, ...) LOGGER_LOG(LOGGER_LEVEL_WARN, fmt, ##__VA_ARGS__)
#define LOG_ERROR(fmt, ...) LOGGER_LOG(LOGGER_LEVEL_ERROR, fmt, ##__VA_ARGS__)
#define LOG_FATAL(fmt, ...) LOGGER_LOG(LOGGER_LEVEL_FATAL, fmt, ##__VA_ARGS__)

/* ---------- 校验宏（失败自动带文件/行号/函数信息的 ERROR 日志） ---------- */

/* 条件失败：打日志并返回指定错误码 */
#define CHECK_RET(condition, err_code_value, fmt, ...) \
    do \
    { \
        if (!(condition)) \
        { \
            LOG_ERROR(fmt, ##__VA_ARGS__); \
            return (err_code_value); \
        } \
    } while (0)

/* 空指针检测：高频路径专用，失败返回 ERR_CODE_NULL_POINTER */
#define CHECK_PTR(ptr) \
    do \
    { \
        if ((ptr) == NULL) \
        { \
            LOG_ERROR("空指针: %s", #ptr); \
            return ERR_CODE_NULL_POINTER; \
        } \
    } while (0)

/* 带自定义信息的空指针检测 */
#define CHECK_PTR_EX(ptr, fmt, ...) \
    do \
    { \
        if ((ptr) == NULL) \
        { \
            LOG_ERROR(fmt, ##__VA_ARGS__); \
            return ERR_CODE_NULL_POINTER; \
        } \
    } while (0)

/* 致命错误：打日志后直接终止程序 */
#define CHECK_FATAL(condition, fmt, ...) \
    do \
    { \
        if (!(condition)) \
        { \
            LOG_FATAL(fmt, ##__VA_ARGS__); \
            abort(); \
        } \
    } while (0)

#endif /* LOGGER_H */

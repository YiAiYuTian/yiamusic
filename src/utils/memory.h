#ifndef YIA_MEMORY_H
#define YIA_MEMORY_H

#include <stddef.h>

/*
 * 项目统一内存分配层：全部内部堆分配经此封装（标准库实现）。
 * - 统一入口便于追踪 / 替换分配器 / 接入内存统计
 * - 主程序编译时定义 YIA_LOGGER_BUILD：函数从核心模块导出
 * - 插件编译时定义 YIA_LOGGER_DLL_IMPORT：函数从核心模块导入
 * - 都不定义（独立程序）：普通静态实现
 * 注意：SDL API 返回的缓冲（SDL_LoadFile / SDL_GlobDirectory / SDL_GetBasePath）
 * 归 SDL 所有，必须继续用 SDL_free 释放，不走本层。
 */

#if defined(_WIN32)
#if defined(YIA_LOGGER_BUILD)
#define YIA_CORE_API __declspec(dllexport)
#elif defined(YIA_LOGGER_DLL_IMPORT)
#define YIA_CORE_API __declspec(dllimport)
#else
#define YIA_CORE_API
#endif
#else
#define YIA_CORE_API __attribute__((visibility("default")))
#endif

YIA_CORE_API void* yia_malloc(size_t size);
YIA_CORE_API void* yia_calloc(size_t count, size_t size);
YIA_CORE_API void* yia_realloc(void* block, size_t size);
YIA_CORE_API char* yia_strdup(const char* text);
YIA_CORE_API void yia_free(void* block);

#endif /* YIA_MEMORY_H */

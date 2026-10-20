#ifndef YIA_STD_H
#define YIA_STD_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include <SDL3/SDL.h>

/*
 * 项目统一的标准库/平台薄封装。
 * 业务代码不直接散落调用 SDL 的字符串、内存、零初始化与文件 IO；
 * 需要替换实现时只改这一层。
 */

void yia_zero(void* ptr, size_t size);
#define YIA_ZERO(value) yia_zero(&(value), sizeof(value))
#define YIA_ZEROA(array) yia_zero((array), sizeof(array))

void* yia_memcpy(void* dst, const void* src, size_t size);
void* yia_memmove(void* dst, const void* src, size_t size);
void* yia_memset(void* dst, int value, size_t size);
int yia_memcmp(const void* a, const void* b, size_t size);

int yia_strcmp(const char* a, const char* b);
int yia_strcasecmp(const char* a, const char* b);
int yia_strncmp(const char* a, const char* b, size_t count);
int yia_strncasecmp(const char* a, const char* b, size_t count);
size_t yia_strlen(const char* text);
char* yia_strchr(const char* text, int ch);
char* yia_strrchr(const char* text, int ch);
char* yia_strstr(const char* text, const char* needle);
size_t yia_strlcpy(char* dst, const char* src, size_t size);
size_t yia_strlcat(char* dst, const char* src, size_t size);
int yia_snprintf(char* dst, size_t size, const char* fmt, ...);
int yia_vsnprintf(char* dst, size_t size, const char* fmt, va_list args);

void yia_free_platform(void* block);

#define YIA_IO_SEEK_SET SDL_IO_SEEK_SET
#define YIA_IO_SEEK_CUR SDL_IO_SEEK_CUR
#define YIA_IO_SEEK_END SDL_IO_SEEK_END

void* yia_load_file(const char* path, size_t* out_size);
SDL_IOStream* yia_io_open(const char* path, const char* mode);
SDL_IOStream* yia_io_from_memory(const void* data, Sint64 size);
size_t yia_io_read(SDL_IOStream* io, void* ptr, size_t size);
size_t yia_io_write(SDL_IOStream* io, const void* ptr, size_t size);
bool yia_io_close(SDL_IOStream* io);
Sint64 yia_io_size(SDL_IOStream* io);
Sint64 yia_io_seek(SDL_IOStream* io, Sint64 offset, SDL_IOWhence whence);
bool yia_path_remove(const char* path);
bool yia_path_rename(const char* old_path, const char* new_path);

#endif /* YIA_STD_H */

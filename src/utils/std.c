#include "utils/std.h"

void yia_zero(void* ptr, size_t size)
{
    if (ptr != NULL && size > 0)
    {
        SDL_memset(ptr, 0, size);
    }
}

void* yia_memcpy(void* dst, const void* src, size_t size)
{
    return SDL_memcpy(dst, src, size);
}

void* yia_memmove(void* dst, const void* src, size_t size)
{
    return SDL_memmove(dst, src, size);
}

void* yia_memset(void* dst, int value, size_t size)
{
    return SDL_memset(dst, value, size);
}

int yia_memcmp(const void* a, const void* b, size_t size)
{
    return SDL_memcmp(a, b, size);
}

int yia_strcmp(const char* a, const char* b)
{
    return SDL_strcmp(a, b);
}

int yia_strcasecmp(const char* a, const char* b)
{
    return SDL_strcasecmp(a, b);
}

int yia_strncmp(const char* a, const char* b, size_t count)
{
    return SDL_strncmp(a, b, count);
}

int yia_strncasecmp(const char* a, const char* b, size_t count)
{
    return SDL_strncasecmp(a, b, count);
}

size_t yia_strlen(const char* text)
{
    return text != NULL ? SDL_strlen(text) : 0;
}

char* yia_strchr(const char* text, int ch)
{
    return text != NULL ? SDL_strchr(text, ch) : NULL;
}

char* yia_strrchr(const char* text, int ch)
{
    return text != NULL ? SDL_strrchr(text, ch) : NULL;
}

char* yia_strstr(const char* text, const char* needle)
{
    return (text != NULL && needle != NULL) ? SDL_strstr(text, needle) : NULL;
}

size_t yia_strlcpy(char* dst, const char* src, size_t size)
{
    return SDL_strlcpy(dst, src, size);
}

size_t yia_strlcat(char* dst, const char* src, size_t size)
{
    return SDL_strlcat(dst, src, size);
}

int yia_vsnprintf(char* dst, size_t size, const char* fmt, va_list args)
{
    return SDL_vsnprintf(dst, size, fmt, args);
}

int yia_snprintf(char* dst, size_t size, const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    int result = SDL_vsnprintf(dst, size, fmt, args);
    va_end(args);
    return result;
}

void yia_free_platform(void* block)
{
    SDL_free(block);
}

void* yia_load_file(const char* path, size_t* out_size)
{
    return SDL_LoadFile(path, out_size);
}

SDL_IOStream* yia_io_open(const char* path, const char* mode)
{
    return SDL_IOFromFile(path, mode);
}

SDL_IOStream* yia_io_from_memory(const void* data, Sint64 size)
{
    return SDL_IOFromConstMem(data, size);
}

size_t yia_io_read(SDL_IOStream* io, void* ptr, size_t size)
{
    return SDL_ReadIO(io, ptr, size);
}

size_t yia_io_write(SDL_IOStream* io, const void* ptr, size_t size)
{
    return SDL_WriteIO(io, ptr, size);
}

bool yia_io_close(SDL_IOStream* io)
{
    return SDL_CloseIO(io);
}

Sint64 yia_io_size(SDL_IOStream* io)
{
    return SDL_GetIOSize(io);
}

Sint64 yia_io_seek(SDL_IOStream* io, Sint64 offset, SDL_IOWhence whence)
{
    return SDL_SeekIO(io, offset, whence);
}

bool yia_path_remove(const char* path)
{
    return SDL_RemovePath(path);
}

bool yia_path_rename(const char* old_path, const char* new_path)
{
    return SDL_RenamePath(old_path, new_path);
}

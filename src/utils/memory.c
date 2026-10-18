#include "memory.h"

#include <stdlib.h>
#include <string.h>

void* yia_malloc(size_t size)
{
    return malloc(size);
}

void* yia_calloc(size_t count, size_t size)
{
    return calloc(count, size);
}

void* yia_realloc(void* block, size_t size)
{
    return realloc(block, size);
}

char* yia_strdup(const char* text)
{
    if (text == NULL)
    {
        return NULL;
    }
    size_t length = strlen(text);
    char* copy = (char*)malloc(length + 1);
    if (copy != NULL)
    {
        memcpy(copy, text, length + 1);
    }
    return copy;
}

void yia_free(void* block)
{
    free(block);
}

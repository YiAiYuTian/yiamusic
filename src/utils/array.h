#ifndef YIA_ARRAY_H
#define YIA_ARRAY_H

#include <stddef.h>

/*
 * 通用动态数组：只管理连续元素存储，不调用元素析构。
 * 需要释放元素内部指针时，由调用方遍历后 yia_array_free。
 */
typedef struct yia_array_s
{
    void* data;
    int count;
    int capacity;
    size_t element_size;
} yia_array_t;

int yia_array_init(yia_array_t* array, size_t element_size);
void yia_array_free(yia_array_t* array);
void yia_array_clear(yia_array_t* array);
int yia_array_reserve(yia_array_t* array, int capacity);
void* yia_array_push(yia_array_t* array);
void* yia_array_at(const yia_array_t* array, int index);
void* yia_array_data(const yia_array_t* array);
int yia_array_count(const yia_array_t* array);

#endif /* YIA_ARRAY_H */

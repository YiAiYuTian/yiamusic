#include "utils/array.h"
#include "utils/memory.h"
#include "utils/std.h"

int yia_array_init(yia_array_t* array, size_t element_size)
{
    if (array == NULL || element_size == 0)
    {
        return -1;
    }
    array->data = NULL;
    array->count = 0;
    array->capacity = 0;
    array->element_size = element_size;
    return 0;
}

void yia_array_free(yia_array_t* array)
{
    if (array == NULL)
    {
        return;
    }
    yia_free(array->data);
    array->data = NULL;
    array->count = 0;
    array->capacity = 0;
    array->element_size = 0;
}

void yia_array_clear(yia_array_t* array)
{
    if (array != NULL)
    {
        array->count = 0;
    }
}

int yia_array_reserve(yia_array_t* array, int capacity)
{
    if (array == NULL || array->element_size == 0)
    {
        return -1;
    }
    if (capacity <= array->capacity)
    {
        return 0;
    }
    int new_capacity = array->capacity > 0 ? array->capacity : 8;
    while (new_capacity < capacity)
    {
        new_capacity *= 2;
    }
    void* grown = yia_realloc(array->data,
                              (size_t)new_capacity * array->element_size);
    if (grown == NULL)
    {
        return -1;
    }
    array->data = grown;
    array->capacity = new_capacity;
    return 0;
}

void* yia_array_push(yia_array_t* array)
{
    if (array == NULL || array->element_size == 0)
    {
        return NULL;
    }
    if (array->count >= array->capacity &&
        yia_array_reserve(array, array->count + 1) != 0)
    {
        return NULL;
    }
    unsigned char* slot = (unsigned char*)array->data +
                          (size_t)array->count * array->element_size;
    yia_memset(slot, 0, array->element_size);
    array->count++;
    return slot;
}

void* yia_array_at(const yia_array_t* array, int index)
{
    if (array == NULL || array->data == NULL || index < 0 || index >= array->count)
    {
        return NULL;
    }
    return (unsigned char*)array->data + (size_t)index * array->element_size;
}

void* yia_array_data(const yia_array_t* array)
{
    return array != NULL ? array->data : NULL;
}

int yia_array_count(const yia_array_t* array)
{
    return array != NULL ? array->count : 0;
}

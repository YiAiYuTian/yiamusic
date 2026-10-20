#ifndef YIA_HASH_H
#define YIA_HASH_H

#include <stddef.h>
#include <stdint.h>

/*
 * 通用开放寻址哈希表（utils 内部单一实现）。
 * - strmap：字符串键 -> void*，键由表复制并持有
 * - u64map：uint64 键 -> void*，值由调用方持有
 *
 * 只负责表结构；值的生命周期由调用方管理。remove 使用 tombstone，
 * 表在负载超过 70% 时翻倍。遍历顺序不稳定。
 */

typedef struct yia_strmap_s yia_strmap_t;
typedef struct yia_u64map_s yia_u64map_t;

typedef void (*yia_strmap_visit_fn)(const char* key, void* value, void* user);
typedef void (*yia_u64map_visit_fn)(uint64_t key, void* value, void* user);

uint64_t yia_hash_string(const char* text);
uint64_t yia_hash_bytes(const void* data, size_t size);
uint64_t yia_hash_u64(uint64_t value);

yia_strmap_t* yia_strmap_create(int initial_capacity);
void yia_strmap_destroy(yia_strmap_t* map);
void* yia_strmap_get(const yia_strmap_t* map, const char* key);
int yia_strmap_put(yia_strmap_t* map, const char* key, void* value);
int yia_strmap_remove(yia_strmap_t* map, const char* key);
int yia_strmap_count(const yia_strmap_t* map);
void yia_strmap_foreach(const yia_strmap_t* map, yia_strmap_visit_fn visit, void* user);

yia_u64map_t* yia_u64map_create(int initial_capacity);
void yia_u64map_destroy(yia_u64map_t* map);
void* yia_u64map_get(const yia_u64map_t* map, uint64_t key);
int yia_u64map_put(yia_u64map_t* map, uint64_t key, void* value);
int yia_u64map_remove(yia_u64map_t* map, uint64_t key);
int yia_u64map_count(const yia_u64map_t* map);
void yia_u64map_foreach(const yia_u64map_t* map, yia_u64map_visit_fn visit, void* user);

#endif /* YIA_HASH_H */

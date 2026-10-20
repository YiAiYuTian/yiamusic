#include "utils/hash.h"
#include "utils/memory.h"
#include "utils/std.h"

#define YIA_HASH_MIN_CAPACITY 16
#define YIA_HASH_LOAD_NUM 7
#define YIA_HASH_LOAD_DEN 10

enum
{
    YIA_HASH_EMPTY = 0,
    YIA_HASH_LIVE = 1,
    YIA_HASH_TOMB = 2
};

struct yia_strmap_entry_s
{
    char* key;
    void* value;
    uint64_t hash;
    uint8_t state;
};

struct yia_strmap_s
{
    struct yia_strmap_entry_s* entries;
    int capacity;
    int count;
    int used;       /* live + tombstone */
};

struct yia_u64map_entry_s
{
    uint64_t key;
    void* value;
    uint64_t hash;
    uint8_t state;
};

struct yia_u64map_s
{
    struct yia_u64map_entry_s* entries;
    int capacity;
    int count;
    int used;
};

uint64_t yia_hash_bytes(const void* data, size_t size)
{
    const unsigned char* bytes = (const unsigned char*)data;
    uint64_t hash = 1469598103934665603ull;
    for (size_t i = 0; i < size; i++)
    {
        hash ^= (uint64_t)bytes[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

uint64_t yia_hash_string(const char* text)
{
    if (text == NULL)
    {
        return 0;
    }
    return yia_hash_bytes(text, yia_strlen(text));
}

uint64_t yia_hash_u64(uint64_t value)
{
    value ^= value >> 30;
    value *= 0xbf58476d1ce4e5b9ull;
    value ^= value >> 27;
    value *= 0x94d049bb133111ebull;
    value ^= value >> 31;
    return value;
}

static int next_capacity(int current, int need)
{
    int capacity = current > 0 ? current : YIA_HASH_MIN_CAPACITY;
    while (capacity < need)
    {
        capacity *= 2;
    }
    return capacity;
}

static int strmap_resize(yia_strmap_t* map, int new_capacity)
{
    struct yia_strmap_entry_s* old = map->entries;
    int old_capacity = map->capacity;

    struct yia_strmap_entry_s* entries =
        (struct yia_strmap_entry_s*)yia_calloc((size_t)new_capacity,
                                               sizeof(struct yia_strmap_entry_s));
    if (entries == NULL)
    {
        return -1;
    }

    map->entries = entries;
    map->capacity = new_capacity;
    map->count = 0;
    map->used = 0;

    for (int i = 0; i < old_capacity; i++)
    {
        if (old[i].state != YIA_HASH_LIVE)
        {
            continue;
        }
        uint64_t slot = old[i].hash & (uint64_t)(new_capacity - 1);
        for (int probe = 0; probe < new_capacity; probe++)
        {
            struct yia_strmap_entry_s* dst =
                &entries[(slot + (uint64_t)probe) & (uint64_t)(new_capacity - 1)];
            if (dst->state == YIA_HASH_EMPTY)
            {
                *dst = old[i];
                dst->state = YIA_HASH_LIVE;
                map->count++;
                map->used++;
                break;
            }
        }
    }

    yia_free(old);
    return 0;
}

static struct yia_strmap_entry_s* strmap_find(const yia_strmap_t* map,
                                              const char* key, uint64_t hash)
{
    if (map == NULL || map->capacity == 0)
    {
        return NULL;
    }
    uint64_t slot = hash & (uint64_t)(map->capacity - 1);
    for (int probe = 0; probe < map->capacity; probe++)
    {
        struct yia_strmap_entry_s* entry =
            &map->entries[(slot + (uint64_t)probe) & (uint64_t)(map->capacity - 1)];
        if (entry->state == YIA_HASH_EMPTY)
        {
            return NULL;
        }
        if (entry->state == YIA_HASH_LIVE && entry->hash == hash &&
            yia_strcmp(entry->key, key) == 0)
        {
            return entry;
        }
    }
    return NULL;
}

yia_strmap_t* yia_strmap_create(int initial_capacity)
{
    yia_strmap_t* map = (yia_strmap_t*)yia_calloc(1, sizeof(*map));
    if (map == NULL)
    {
        return NULL;
    }
    int capacity = next_capacity(0, initial_capacity > 0 ? initial_capacity : YIA_HASH_MIN_CAPACITY);
    map->entries = (struct yia_strmap_entry_s*)yia_calloc(
        (size_t)capacity, sizeof(struct yia_strmap_entry_s));
    if (map->entries == NULL)
    {
        yia_free(map);
        return NULL;
    }
    map->capacity = capacity;
    return map;
}

void yia_strmap_destroy(yia_strmap_t* map)
{
    if (map == NULL)
    {
        return;
    }
    for (int i = 0; i < map->capacity; i++)
    {
        if (map->entries[i].state == YIA_HASH_LIVE)
        {
            yia_free(map->entries[i].key);
        }
    }
    yia_free(map->entries);
    yia_free(map);
}

void* yia_strmap_get(const yia_strmap_t* map, const char* key)
{
    if (key == NULL)
    {
        return NULL;
    }
    struct yia_strmap_entry_s* entry =
        strmap_find(map, key, yia_hash_string(key));
    return entry != NULL ? entry->value : NULL;
}

int yia_strmap_put(yia_strmap_t* map, const char* key, void* value)
{
    if (map == NULL || key == NULL)
    {
        return -1;
    }
    uint64_t hash = yia_hash_string(key);
    struct yia_strmap_entry_s* existing = strmap_find(map, key, hash);
    if (existing != NULL)
    {
        existing->value = value;
        return 0;
    }

    if ((map->used + 1) * YIA_HASH_LOAD_DEN >
        map->capacity * YIA_HASH_LOAD_NUM)
    {
        int capacity = next_capacity(map->capacity, map->capacity + 1);
        if (strmap_resize(map, capacity) != 0)
        {
            return -1;
        }
    }

    char* key_copy = yia_strdup(key);
    if (key_copy == NULL)
    {
        return -1;
    }

    uint64_t slot = hash & (uint64_t)(map->capacity - 1);
    for (int probe = 0; probe < map->capacity; probe++)
    {
        struct yia_strmap_entry_s* entry =
            &map->entries[(slot + (uint64_t)probe) & (uint64_t)(map->capacity - 1)];
        if (entry->state != YIA_HASH_LIVE)
        {
            if (entry->state == YIA_HASH_TOMB)
            {
                /* tombstone 已计入 used，不额外增加 used */
            }
            else
            {
                map->used++;
            }
            entry->key = key_copy;
            entry->value = value;
            entry->hash = hash;
            entry->state = YIA_HASH_LIVE;
            map->count++;
            return 1;
        }
    }

    yia_free(key_copy);
    return -1;
}

int yia_strmap_remove(yia_strmap_t* map, const char* key)
{
    if (map == NULL || key == NULL)
    {
        return 0;
    }
    struct yia_strmap_entry_s* entry =
        strmap_find(map, key, yia_hash_string(key));
    if (entry == NULL)
    {
        return 0;
    }
    yia_free(entry->key);
    entry->key = NULL;
    entry->value = NULL;
    entry->hash = 0;
    entry->state = YIA_HASH_TOMB;
    map->count--;
    return 1;
}

int yia_strmap_count(const yia_strmap_t* map)
{
    return map != NULL ? map->count : 0;
}

void yia_strmap_foreach(const yia_strmap_t* map, yia_strmap_visit_fn visit, void* user)
{
    if (map == NULL || visit == NULL)
    {
        return;
    }
    for (int i = 0; i < map->capacity; i++)
    {
        if (map->entries[i].state == YIA_HASH_LIVE)
        {
            visit(map->entries[i].key, map->entries[i].value, user);
        }
    }
}

static int u64map_resize(yia_u64map_t* map, int new_capacity)
{
    struct yia_u64map_entry_s* old = map->entries;
    int old_capacity = map->capacity;

    struct yia_u64map_entry_s* entries =
        (struct yia_u64map_entry_s*)yia_calloc((size_t)new_capacity,
                                               sizeof(struct yia_u64map_entry_s));
    if (entries == NULL)
    {
        return -1;
    }

    map->entries = entries;
    map->capacity = new_capacity;
    map->count = 0;
    map->used = 0;

    for (int i = 0; i < old_capacity; i++)
    {
        if (old[i].state != YIA_HASH_LIVE)
        {
            continue;
        }
        uint64_t slot = old[i].hash & (uint64_t)(new_capacity - 1);
        for (int probe = 0; probe < new_capacity; probe++)
        {
            struct yia_u64map_entry_s* dst =
                &entries[(slot + (uint64_t)probe) & (uint64_t)(new_capacity - 1)];
            if (dst->state == YIA_HASH_EMPTY)
            {
                *dst = old[i];
                dst->state = YIA_HASH_LIVE;
                map->count++;
                map->used++;
                break;
            }
        }
    }

    yia_free(old);
    return 0;
}

static struct yia_u64map_entry_s* u64map_find(const yia_u64map_t* map,
                                              uint64_t key, uint64_t hash)
{
    if (map == NULL || map->capacity == 0)
    {
        return NULL;
    }
    uint64_t slot = hash & (uint64_t)(map->capacity - 1);
    for (int probe = 0; probe < map->capacity; probe++)
    {
        struct yia_u64map_entry_s* entry =
            &map->entries[(slot + (uint64_t)probe) & (uint64_t)(map->capacity - 1)];
        if (entry->state == YIA_HASH_EMPTY)
        {
            return NULL;
        }
        if (entry->state == YIA_HASH_LIVE && entry->hash == hash && entry->key == key)
        {
            return entry;
        }
    }
    return NULL;
}

yia_u64map_t* yia_u64map_create(int initial_capacity)
{
    yia_u64map_t* map = (yia_u64map_t*)yia_calloc(1, sizeof(*map));
    if (map == NULL)
    {
        return NULL;
    }
    int capacity = next_capacity(0, initial_capacity > 0 ? initial_capacity : YIA_HASH_MIN_CAPACITY);
    map->entries = (struct yia_u64map_entry_s*)yia_calloc(
        (size_t)capacity, sizeof(struct yia_u64map_entry_s));
    if (map->entries == NULL)
    {
        yia_free(map);
        return NULL;
    }
    map->capacity = capacity;
    return map;
}

void yia_u64map_destroy(yia_u64map_t* map)
{
    if (map == NULL)
    {
        return;
    }
    yia_free(map->entries);
    yia_free(map);
}

void* yia_u64map_get(const yia_u64map_t* map, uint64_t key)
{
    struct yia_u64map_entry_s* entry = u64map_find(map, key, yia_hash_u64(key));
    return entry != NULL ? entry->value : NULL;
}

int yia_u64map_put(yia_u64map_t* map, uint64_t key, void* value)
{
    if (map == NULL)
    {
        return -1;
    }
    uint64_t hash = yia_hash_u64(key);
    struct yia_u64map_entry_s* existing = u64map_find(map, key, hash);
    if (existing != NULL)
    {
        existing->value = value;
        return 0;
    }

    if ((map->used + 1) * YIA_HASH_LOAD_DEN >
        map->capacity * YIA_HASH_LOAD_NUM)
    {
        int capacity = next_capacity(map->capacity, map->capacity + 1);
        if (u64map_resize(map, capacity) != 0)
        {
            return -1;
        }
    }

    uint64_t slot = hash & (uint64_t)(map->capacity - 1);
    for (int probe = 0; probe < map->capacity; probe++)
    {
        struct yia_u64map_entry_s* entry =
            &map->entries[(slot + (uint64_t)probe) & (uint64_t)(map->capacity - 1)];
        if (entry->state != YIA_HASH_LIVE)
        {
            if (entry->state == YIA_HASH_EMPTY)
            {
                map->used++;
            }
            entry->key = key;
            entry->value = value;
            entry->hash = hash;
            entry->state = YIA_HASH_LIVE;
            map->count++;
            return 1;
        }
    }
    return -1;
}

int yia_u64map_remove(yia_u64map_t* map, uint64_t key)
{
    if (map == NULL)
    {
        return 0;
    }
    struct yia_u64map_entry_s* entry = u64map_find(map, key, yia_hash_u64(key));
    if (entry == NULL)
    {
        return 0;
    }
    entry->key = 0;
    entry->value = NULL;
    entry->hash = 0;
    entry->state = YIA_HASH_TOMB;
    map->count--;
    return 1;
}

int yia_u64map_count(const yia_u64map_t* map)
{
    return map != NULL ? map->count : 0;
}

void yia_u64map_foreach(const yia_u64map_t* map, yia_u64map_visit_fn visit, void* user)
{
    if (map == NULL || visit == NULL)
    {
        return;
    }
    for (int i = 0; i < map->capacity; i++)
    {
        if (map->entries[i].state == YIA_HASH_LIVE)
        {
            visit(map->entries[i].key, map->entries[i].value, user);
        }
    }
}

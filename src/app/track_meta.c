#include "app/track_meta.h"

#include "audio/audio_decoder.h"
#include "utils/memory.h"
#include "utils/utils.h"

#include <SDL3/SDL.h>

#define YIA_TRACK_META_BUCKETS 256
#define YIA_TRACK_META_NAME_MAX 512

struct track_meta_entry
{
    char* path;
    char* title;
    char* artist;
    char* album;
    double duration;
    int loaded;
    struct track_meta_entry* next;
};

static struct track_meta_entry* g_buckets[YIA_TRACK_META_BUCKETS];
static int g_count;

static unsigned int path_hash(const char* path)
{
    unsigned int hash = 2166136261u;
    while (*path != '\0')
    {
        hash ^= (unsigned char)*path++;
        hash *= 16777619u;
    }
    return hash % YIA_TRACK_META_BUCKETS;
}

void track_meta_init(void)
{
    SDL_zeroa(g_buckets);
    g_count = 0;
}

static struct track_meta_entry* find_entry(const char* path)
{
    struct track_meta_entry* entry = g_buckets[path_hash(path)];
    while (entry != NULL)
    {
        if (SDL_strcmp(entry->path, path) == 0)
        {
            return entry;
        }
        entry = entry->next;
    }
    return NULL;
}

static void load_entry(struct track_meta_entry* entry)
{
    char base[YIA_TRACK_META_NAME_MAX];
    utils_basename_no_ext(entry->path, base, (int)sizeof(base));
    entry->title = yia_strdup(base[0] != '\0' ? base : entry->path);
    entry->artist = yia_strdup("");
    entry->album = yia_strdup("");

    if (utils_is_url(entry->path))
    {
        return;   /* 不因列表绘制去连接网络 */
    }

    struct audio_decoder* decoder = NULL;
    if (audio_decoder_open(&decoder, entry->path) != 0)
    {
        return;
    }

    const char* title = audio_decoder_get_title(decoder);
    const char* artist = audio_decoder_get_artist(decoder);
    const char* album = audio_decoder_get_album(decoder);
    if (title != NULL && title[0] != '\0')
    {
        yia_free(entry->title);
        entry->title = yia_strdup(title);
    }
    if (artist != NULL && artist[0] != '\0')
    {
        yia_free(entry->artist);
        entry->artist = yia_strdup(artist);
    }
    if (album != NULL && album[0] != '\0')
    {
        yia_free(entry->album);
        entry->album = yia_strdup(album);
    }
    entry->duration = audio_decoder_get_duration(decoder);
    audio_decoder_close(&decoder);
}

int track_meta_get(const char* path, struct track_meta_view* out)
{
    if (path == NULL || out == NULL)
    {
        return 0;
    }

    struct track_meta_entry* entry = find_entry(path);
    if (entry == NULL)
    {
        entry = (struct track_meta_entry*)yia_calloc(1, sizeof(*entry));
        if (entry == NULL)
        {
            return 0;
        }
        entry->path = yia_strdup(path);
        if (entry->path == NULL)
        {
            yia_free(entry);
            return 0;
        }
        unsigned int bucket = path_hash(path);
        entry->next = g_buckets[bucket];
        g_buckets[bucket] = entry;
        g_count++;
    }

    if (!entry->loaded)
    {
        load_entry(entry);
        entry->loaded = 1;
    }

    out->path = entry->path;
    out->title = entry->title;
    out->artist = entry->artist;
    out->album = entry->album;
    out->duration = entry->duration;
    return 1;
}

int track_meta_count(void)
{
    return g_count;
}

void track_meta_shutdown(void)
{
    for (int i = 0; i < YIA_TRACK_META_BUCKETS; i++)
    {
        struct track_meta_entry* entry = g_buckets[i];
        while (entry != NULL)
        {
            struct track_meta_entry* next = entry->next;
            yia_free(entry->path);
            yia_free(entry->title);
            yia_free(entry->artist);
            yia_free(entry->album);
            yia_free(entry);
            entry = next;
        }
        g_buckets[i] = NULL;
    }
    g_count = 0;
}

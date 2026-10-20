#include "app/track_meta.h"

#include "audio/audio_decoder.h"
#include "utils/hash.h"
#include "utils/memory.h"
#include "utils/utils.h"

#include <SDL3/SDL.h>

#define YIA_TRACK_META_NAME_MAX 512

struct track_meta_entry_s
{
    char* path;
    char* title;
    char* artist;
    char* album;
    double duration;
    int loaded;
    struct track_meta_entry_s* next;
};

static yia_strmap_t* g_meta;

void track_meta_init(void)
{
    if (g_meta == NULL)
    {
        g_meta = yia_strmap_create(256);
    }
}

static struct track_meta_entry_s* find_entry(const char* path)
{
    return (struct track_meta_entry_s*)yia_strmap_get(g_meta, path);
}

static void load_entry(struct track_meta_entry_s* entry)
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

    struct audio_decoder_s* decoder = NULL;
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

int track_meta_get(const char* path, struct track_meta_view_s* out)
{
    if (path == NULL || out == NULL)
    {
        return 0;
    }

    struct track_meta_entry_s* entry = find_entry(path);
    if (entry == NULL)
    {
        entry = (struct track_meta_entry_s*)yia_calloc(1, sizeof(*entry));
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
        if (yia_strmap_put(g_meta, entry->path, entry) < 0)
        {
            yia_free(entry->path);
            yia_free(entry);
            return 0;
        }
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


static void track_meta_free_entry(const char* key, void* value, void* user)
{
    (void)key;
    (void)user;
    struct track_meta_entry_s* entry = (struct track_meta_entry_s*)value;
    yia_free(entry->path);
    yia_free(entry->title);
    yia_free(entry->artist);
    yia_free(entry->album);
    yia_free(entry);
}

void track_meta_shutdown(void)
{
    if (g_meta != NULL)
    {
        yia_strmap_foreach(g_meta, track_meta_free_entry, NULL);
        yia_strmap_destroy(g_meta);
        g_meta = NULL;
    }
}

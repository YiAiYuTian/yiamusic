#include "app/app.h"
#include "app/theme.h"
#include "app/track_meta.h"
#include "app/media_keys.h"
#include "app/app_state.h"
#include "app/desktop_lyrics.h"
#include "config/settings.h"
#include <stdio.h>
#include <stdarg.h>
#include "utils/logger.h"
#include "utils/memory.h"
#include "app/plugins.h"
#include "app/window_frame.h"
#include "render/render_gpu.h"
#include "render/render_text.h"
#include "audio/audio_decoder.h"
#include "audio/audio_eq.h"
#include "audio/lyrics.h"
#include "utils/utils.h"
#include <string.h>

/* CUE 分轨元数据（定义在后，app_destroy / collect_initial_tracks 需前向声明） */
static void cue_meta_ensure(struct app_context* app, int count);
static void cue_meta_free(struct app_context* app);
static void playlist_append_direct(struct app_context* app, const char* path,
                                   double offset, double duration, const char* title);
static void expand_cue(struct app_context* app, const char* cue_path);

/* ---------- 下一首预载（切歌异步化） ----------
 * 当前曲目开始播放后，后台线程预打开"下一首"的解码器；
 * 用户切到该曲时主线程直接接管已打开的句柄，避免阻塞在
 * avformat_open_input / find_stream_info / 解码器初始化上（慢盘掉帧的根源）。
 * 结构体定义必须在文件顶部：app_destroy 在文件开头就要访问其字段。 */

struct track_load_job
{
    char* path;                      /* 预载曲目的绝对路径（strdup 副本，归 job 所有） */
    int index;                       /* 列表序号 */
    SDL_Thread* thread;              /* 后台线程（完成后 join 回收） */
    SDL_AtomicInt done;              /* 1 = 线程已写入 decoder/result */
    struct audio_decoder* decoder;   /* 结果：成功非 NULL（线程写；join 后主线程读） */
    int result;                      /* audio_decoder_open 返回值 */
};

/* 按循环模式推断"下一首"；-1 = 无需预载（预载与无缝接歌共用；实现在本文件下方） */
static int next_track_index(const struct app_context* app);
/* 封面纹理重建（手动切歌 / 无缝接歌共用；实现在本文件下方） */
static void refresh_album_art(struct app_context* app, const struct audio_decoder* decoder);

/* ---------- 创建与销毁 ---------- */

struct app_context* app_create(void)
{
    struct app_context* app = (struct app_context*)yia_calloc(1, sizeof(struct app_context));
    if (app != NULL)
    {
        app->current_index = -1;
        app->volume_before_mute = -1.0f;
        app->next_preload_index = -1;
        app->cached_duration = -1.0;   /* 未缓存：首次 get_duration 时填充 */
    }
    return app;
}

void app_destroy(struct app_context* app)
{
    if (app == NULL)
    {
        return;
    }

    /* 退出前落盘运行时设置（窗口仍存活，可读取位置尺寸） */
    app_state_save_settings(app);

    /* 预载线程只访问自己的 job（path 副本 + decoder），
       这里 join 等待其结束再释放，避免悬空线程访问已释放内存 */
    if (app->pending_load != NULL)
    {
        struct track_load_job* job = app->pending_load;
        SDL_WaitThread(job->thread, NULL);
        if (job->decoder != NULL)
        {
            audio_decoder_close(&job->decoder);
        }
        yia_free(job->path);
        yia_free(job);
        app->pending_load = NULL;
    }

    plugins_shutdown(app);

    /* EQ 所有权在 app：先摘除（播放器停线程前）再销毁 */
    if (app->player != NULL)
    {
        audio_player_set_eq(app->player, NULL);
        audio_player_destroy(app->player);
    }
    if (app->eq != NULL)
    {
        audio_eq_destroy(app->eq);
        app->eq = NULL;
    }
    if (app->fft != NULL)
    {
        audio_fft_destroy(app->fft);
    }
    if (app->text != NULL)
    {
        render_text_destroy(app->text);
    }
    if (app->album_texture != NULL)
    {
        render_gpu_destroy_texture(app->renderer, (SDL_GPUTexture*)app->album_texture);
        app->album_texture = NULL;
    }
    if (app->album_texture_pending_destroy != NULL)
    {
        render_gpu_destroy_texture(app->renderer,
                                   (SDL_GPUTexture*)app->album_texture_pending_destroy);
        app->album_texture_pending_destroy = NULL;
    }
    if (app->album_pending_rgba != NULL)
    {
        yia_free(app->album_pending_rgba);
        app->album_pending_rgba = NULL;
    }
    /* 插件纹理兜底清理（插件未释放的残留，退出时统一销毁） */
    while (app->live_textures != NULL)
    {
        struct live_texture* doomed = app->live_textures;
        app->live_textures = doomed->next;
        if (doomed->tex != NULL && app->renderer != NULL)
        {
            render_gpu_destroy_texture(app->renderer, doomed->tex);
        }
        yia_free(doomed);
    }
    if (app->desktop_lyrics != NULL)
    {
        desktop_lyrics_destroy(app->desktop_lyrics);
        app->desktop_lyrics = NULL;
    }
    if (app->renderer != NULL)
    {
        render_gpu_destroy(app->renderer);
    }
    if (app->window != NULL)
    {
        SDL_DestroyWindow(app->window);
    }
    if (app->pending_mutex != NULL)
    {
        SDL_DestroyMutex(app->pending_mutex);
    }
    for (int i = 0; i < app->favorites_count; i++)
    {
        yia_free(app->favorites[i]);
    }
    yia_free(app->favorites);
    if (app->lyrics != NULL)
    {
        lyrics_destroy(app->lyrics);
    }
    for (int i = 0; i < app->playlist_names_count; i++)
    {
        yia_free(app->playlist_names[i]);
    }
    yia_free(app->playlist_names);
    utils_free_path_list(app->playlist, app->playlist_count);
    track_meta_shutdown();
    cue_meta_free(app);
    utils_free_path_list(app->pending_paths, app->pending_path_count);
    for (int i = 0; i < app->history_count; i++)
    {
        yia_free(app->history[i].path);
        app->history[i].path = NULL;
    }
    yia_free(app);
}

/* ---------- 配置与歌曲列表 ---------- */

/* m3u8 解析（定义在后，collect_initial_tracks 需前向声明） */
static void app_add_m3u8(struct app_context* app, const char* m3u8_path);

static void load_config(struct app_context* app)
{
    config_set_defaults(&app->config);

    char ini_path[YIA_UTILS_MAX_PATH];
    const char* base_path = SDL_GetBasePath();   /* SDL 内部缓存，不可释放 */
    if (base_path != NULL)
    {
        SDL_snprintf(ini_path, sizeof(ini_path), "%s%s", base_path, YIA_CONFIG_INI_NAME);
        config_load_file(&app->config, ini_path);
    }

    /* 上次会话状态：ini 显式写出的键优先，其余由 yiamusic.settings 接管 */
    app_state_load_settings(app);

    /* 主题/语言（ini 启动生效；C 键会话内切换，背景由 renderer 就绪处补设） */
    theme_set(app->config.theme);
    theme_set_lang(app->config.lang);
}

static int playlist_path_same(const char* a, const char* b)
{
    if (a == NULL || b == NULL) return a == b;
    while (*a != '\0' && *b != '\0')
    {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca == '/') ca = '\\';
        if (cb == '/') cb = '\\';
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
    }
    return *a == '\0' && *b == '\0';
}
static int playlist_has_path(struct app_context* app, const char* path)
{
    for (int i = 0; i < app->playlist_count; i++)
    {
        if (app->playlist[i] != NULL && playlist_path_same(app->playlist[i], path))
        {
            return 1;
        }
    }
    return 0;
}

/* 扫描目录，只追加列表中不存在的文件；保留已有顺序，新文件追加到末尾 */
static void append_directory_unique(struct app_context* app, const char* dir)
{
    if (app == NULL || dir == NULL || dir[0] == '\0') return;
    char** extra = NULL;
    int extra_count = 0;
    utils_scan_path(dir, &extra, &extra_count);
    for (int i = 0; i < extra_count; i++)
    {
        if (extra[i] == NULL) continue;
        if (!playlist_has_path(app, extra[i]))
        {
            utils_scan_add_path(extra[i], &app->playlist, &app->playlist_count);
        }
        yia_free(extra[i]);
    }
    yia_free(extra);
    cue_meta_ensure(app, app->playlist_count);
}
/* 收集命令行参数、配置目录与默认音乐目录；返回是否来自命令行指定 */
static int collect_initial_tracks(struct app_context* app, int argc, char** argv)
{
    int from_arguments = 0;
    for (int i = 1; i < argc; i++)
    {
        if (argv[i][0] == '-')
        {
            continue;   /* 跳过选项参数 */
        }
        int before = app->playlist_count;
        if (utils_path_is_m3u8(argv[i]))
        {
            app_add_m3u8(app, argv[i]);
        }
        else
        {
            utils_scan_path(argv[i], &app->playlist, &app->playlist_count);
        }
        if (app->playlist_count > before)
        {
            from_arguments = 1;
        }
    }
    cue_meta_ensure(app, app->playlist_count);

    /* S 保存的 yiamusic_playlist.m3u8 恢复当前顺序；随后扫描目录只追加新文件到末尾 */
    if (!from_arguments)
    {
        const char* base_path = SDL_GetBasePath();   /* SDL 内部缓存，不可释放 */
        if (base_path != NULL)
        {
            char saved_path[YIA_UTILS_MAX_PATH];
            SDL_snprintf(saved_path, sizeof(saved_path), "%syiamusic_playlist.m3u8", base_path);
            SDL_PathInfo info;
            if (SDL_GetPathInfo(saved_path, &info) && info.type == SDL_PATHTYPE_FILE)
            {
                app_add_m3u8(app, saved_path);
                LOG_INFO("app: 已恢复保存的播放列表（%d 首）", app->playlist_count);
            }
        }

        if (app->config.music_dir[0] != '\0')
        {
            if (utils_is_directory(app->config.music_dir))
            {
                append_directory_unique(app, app->config.music_dir);
            }
            else
            {
                LOG_WARN("app: 配置的 music_dir 不是可读目录: %s", app->config.music_dir);
            }
        }

        if (base_path != NULL)
        {
            char music_dir[YIA_UTILS_MAX_PATH];
            SDL_snprintf(music_dir, sizeof(music_dir), "%smusic", base_path);
            if (utils_is_directory(music_dir))
            {
                append_directory_unique(app, music_dir);
            }
            else if (app->playlist_count == 0)
            {
                LOG_INFO("app: 默认音乐目录不存在（%s），显示空状态引导", music_dir);
            }
        }
    }
    cue_meta_ensure(app, app->playlist_count);
    return from_arguments;
}

/* 播放历史：最近 YIA_PLAY_HISTORY_MAX 首（环形；同曲连续播放仅更新时间） */
#define YIA_PLAY_HISTORY_MAX ((int)(sizeof(((struct app_context*)0)->history) / \
                                  sizeof(((struct app_context*)0)->history[0])))

static void app_push_history(struct app_context* app)
{
    if (app == NULL || app->current_index < 0 || app->current_index >= app->playlist_count)
    {
        return;
    }
    const char* path = app->playlist[app->current_index];
    double now = utils_monotonic_seconds();

    /* 与最近一条相同：只刷新时间（连续循环播放不产生重复条目） */
    int newest = (app->history_count > 0) ? (app->history_cursor + app->history_count - 1) %
                                              YIA_PLAY_HISTORY_MAX
                                          : -1;
    if (newest >= 0 && app->history[newest].path != NULL &&
        SDL_strcmp(app->history[newest].path, path) == 0)
    {
        app->history[newest].played_at = now;
        return;
    }

    if (app->history[app->history_cursor].path != NULL)
    {
        yia_free(app->history[app->history_cursor].path);
        app->history[app->history_cursor].path = NULL;
    }
    app->history[app->history_cursor].path = yia_strdup(path);
    app->history[app->history_cursor].played_at = now;
    app->history_cursor = (app->history_cursor + 1) % YIA_PLAY_HISTORY_MAX;
    if (app->history_count < YIA_PLAY_HISTORY_MAX)
    {
        app->history_count++;
    }
}

/* 插件事件：当前曲目信息广播 */
static void notify_track_event(struct app_context* app, int event)
{
    yia_track_info info;
    if (app->current_index >= 0)
    {
        /* 切歌/元数据就绪时刷新一次时长缓存（此后 UI 每帧读缓存，不碰解码锁） */
        app->cached_duration = audio_player_get_duration(app->player);
        if (app->cue_durations != NULL && app->cue_durations[app->current_index] > 0.0)
        {
            app->cached_duration = app->cue_durations[app->current_index];
        }
        info.path = app->playlist[app->current_index];
        info.title = app->title;
        info.artist = app->artist;
        info.album = app->album;
        info.duration = app->cached_duration;
        info.index = app->current_index;
        info.count = app->playlist_count;
        if (event == YIA_EVENT_TRACK_START)
        {
            /* 先写历史再广播：插件在 TRACK_START 回调内即可读到刚写入的条目 */
            app_push_history(app);
        }
        plugins_notify(app, event, &info);
        if (event == YIA_EVENT_TRACK_START)
        {
            /* on_metadata 回调：元数据就绪（手动切歌与无缝接歌共用此路径） */
            plugins_notify_metadata(app, &info);
        }
    }
}

/* 插件事件：播放状态广播 */
static void notify_state_event(struct app_context* app)
{
    int state = (int)audio_player_get_state(app->player);
    plugins_notify(app, YIA_EVENT_STATE_CHANGED, &state);
}

/* 插件事件：音量广播 */
static void notify_volume_event(struct app_context* app)
{
    plugins_notify(app, YIA_EVENT_VOLUME, &app->volume);
}

/* 本地化取词：所有用户可见文案走 theme 文案表（未知 key 原样返回） */
static const char* ui_text(const char* key)
{
    return theme_get_text(key);
}

static const char* loop_mode_text(int mode)
{
    switch (mode)
    {
    case APP_LOOP_ONE:
        return ui_text("loop_one");
    case APP_LOOP_RANDOM:
        return ui_text("loop_random");
    case APP_LOOP_OFF:
        return ui_text("loop_off");
    case APP_LOOP_ALL:
    default:
        return ui_text("loop_all");
    }
}

static const char* visual_style_text(int style)
{
    switch (style)
    {
    case APP_VISUAL_COMET:
        return ui_text("style_comet");
    case APP_VISUAL_WAVEFORM:
        return ui_text("style_waveform");
    case APP_VISUAL_CIRCULAR:
        return ui_text("style_circular");
    case APP_VISUAL_BARS:
        return ui_text("style_bars");
    default:
        return ui_text("style_custom");
    }
}

/* 读取当前曲目的元数据（缺失时回退到文件名） */
static void set_track_metadata(struct app_context* app, const struct audio_decoder* decoder, const char* path)
{
    const char* title = audio_decoder_get_title(decoder);
    const char* artist = audio_decoder_get_artist(decoder);
    const char* album = audio_decoder_get_album(decoder);

    if (title != NULL && title[0] != '\0')
    {
        SDL_strlcpy(app->title, title, sizeof(app->title));
    }
    else
    {
        utils_basename_no_ext(path, app->title, sizeof(app->title));
    }

    SDL_strlcpy(app->artist, artist != NULL ? artist : "", sizeof(app->artist));
    SDL_strlcpy(app->album, album != NULL ? album : "", sizeof(app->album));
}

/* ---------- 播放列表显示名缓存 ----------
 * utils_basename_no_ext 每帧对每个可见行重算属无谓开销：
 * 列表只增不减，这里在加歌时对新增条目增量计算一次 basename。 */

/* ---------- 播放队列操作（move/remove/shuffle/sort） ----------
 * 全部操作 playlist + playlist_names 双数组并同步缓存；
 * 当前曲目/预载解码器的索引同步前移；操作后触发 QUEUE_CHANGED。 */

static void app_save_playlist(struct app_context* app);

void app_queue_remove(struct app_context* app, int index)
{
    if (app == NULL || index < 0 || index >= app->playlist_count)
    {
        return;
    }
    /* 当前曲目不可移除（引擎正在使用） */
    if (index == app->current_index)
    {
        app_show_toast(app, ui_text("toast_cannot_remove_current"));
        return;
    }

    yia_free(app->playlist[index]);
    if (index < app->playlist_names_count && app->playlist_names[index] != NULL)
    {
        yia_free(app->playlist_names[index]);
    }
    if (app->cue_titles != NULL && app->cue_titles[index] != NULL)
    {
        yia_free(app->cue_titles[index]);
    }
    if (app->cue_offsets != NULL)
    {
        SDL_memmove(&app->cue_offsets[index], &app->cue_offsets[index + 1],
                    (size_t)(app->playlist_count - index - 1) * sizeof(double));
        SDL_memmove(&app->cue_durations[index], &app->cue_durations[index + 1],
                    (size_t)(app->playlist_count - index - 1) * sizeof(double));
        SDL_memmove(&app->cue_titles[index], &app->cue_titles[index + 1],
                    (size_t)(app->playlist_count - index - 1) * sizeof(char*));
    }
    SDL_memmove(&app->playlist[index], &app->playlist[index + 1],
                (size_t)(app->playlist_count - index - 1) * sizeof(char*));
    if (index < app->playlist_names_count)
    {
        SDL_memmove(&app->playlist_names[index], &app->playlist_names[index + 1],
                    (size_t)(app->playlist_names_count - index - 1) * sizeof(char*));
    }
    app->playlist_count--;
    if (app->playlist_names_count > app->playlist_count)
    {
        app->playlist_names_count = app->playlist_count;
    }

    if (app->current_index > index)
    {
        app->current_index--;
    }

    /* 收藏路径索引不变（按路径匹配），播放列表自动落盘 */
    app_save_playlist(app);
    plugins_notify(app, YIA_EVENT_QUEUE_CHANGED, NULL);
}

void app_queue_move(struct app_context* app, int from, int to)
{
    if (app == NULL || from == to ||
        from < 0 || from >= app->playlist_count ||
        to < 0 || to >= app->playlist_count)
    {
        return;
    }

    char* path = app->playlist[from];
    char* name = (from < app->playlist_names_count) ? app->playlist_names[from] : NULL;
    double offset = app->cue_offsets != NULL ? app->cue_offsets[from] : 0.0;
    double duration = app->cue_durations != NULL ? app->cue_durations[from] : 0.0;
    char* cue_title = app->cue_titles != NULL ? app->cue_titles[from] : NULL;

    if (from < to)
    {
        SDL_memmove(&app->playlist[from], &app->playlist[from + 1],
                    (size_t)(to - from) * sizeof(char*));
        if (from < app->playlist_names_count)
        {
            SDL_memmove(&app->playlist_names[from], &app->playlist_names[from + 1],
                        (size_t)(SDL_min(to, app->playlist_names_count - 1) - from) * sizeof(char*));
        }
    }
    else
    {
        SDL_memmove(&app->playlist[to + 1], &app->playlist[to],
                    (size_t)(from - to) * sizeof(char*));
        if (to < app->playlist_names_count)
        {
            SDL_memmove(&app->playlist_names[to + 1], &app->playlist_names[to],
                        (size_t)(SDL_min(from, app->playlist_names_count) - to - 1) * sizeof(char*));
        }
    }
    app->playlist[to] = path;
    if (name != NULL && to < app->playlist_names_count)
    {
        app->playlist_names[to] = name;
    }
    if (app->cue_offsets != NULL)
    {
        app->cue_offsets[to] = offset;
        app->cue_durations[to] = duration;
        app->cue_titles[to] = cue_title;
    }

    /* 当前曲目索引跟随移动 */
    if (app->current_index == from)
    {
        app->current_index = to;
    }
    else if (from < app->current_index && to >= app->current_index)
    {
        app->current_index--;
    }
    else if (from > app->current_index && to <= app->current_index)
    {
        app->current_index++;
    }

    app_save_playlist(app);
    plugins_notify(app, YIA_EVENT_QUEUE_CHANGED, NULL);
}

void app_queue_shuffle(struct app_context* app)
{
    if (app == NULL || app->playlist_count <= 1)
    {
        return;
    }

    int current_path_index = -1;
    /* 记住当前曲目在数组中的位置，洗完后追踪它 */
    for (int i = 0; i < app->playlist_count; i++)
    {
        if (i == app->current_index)
        {
            current_path_index = i;
            break;
        }
    }
    const char* current_path = current_path_index >= 0 ? app->playlist[current_path_index] : NULL;

    /* Fisher-Yates 洗牌 */
    for (int i = app->playlist_count - 1; i > 0; i--)
    {
        int j = SDL_rand(i + 1);
        char* tmp_path = app->playlist[i];
        app->playlist[i] = app->playlist[j];
        app->playlist[j] = tmp_path;
        if (app->cue_offsets != NULL)
        {
            double tmp_off = app->cue_offsets[i];
            double tmp_dur = app->cue_durations[i];
            char* tmp_cue = app->cue_titles[i];
            app->cue_offsets[i] = app->cue_offsets[j];
            app->cue_durations[i] = app->cue_durations[j];
            app->cue_titles[i] = app->cue_titles[j];
            app->cue_offsets[j] = tmp_off;
            app->cue_durations[j] = tmp_dur;
            app->cue_titles[j] = tmp_cue;
        }
        if (i < app->playlist_names_count && j < app->playlist_names_count)
        {
            char* tmp_name = app->playlist_names[i];
            app->playlist_names[i] = app->playlist_names[j];
            app->playlist_names[j] = tmp_name;
        }
    }

    /* 找回当前曲目的新索引 */
    if (current_path != NULL)
    {
        for (int i = 0; i < app->playlist_count; i++)
        {
            if (SDL_strcmp(app->playlist[i], current_path) == 0)
            {
                app->current_index = i;
                break;
            }
        }
    }

    app_save_playlist(app);
    plugins_notify(app, YIA_EVENT_QUEUE_CHANGED, NULL);
}

void app_queue_sort_by_path(struct app_context* app)
{
    if (app == NULL || app->playlist_count <= 1)
    {
        return;
    }

    /* 简单插入排序（列表一般 < 千首） */
    const char* current_path = app->current_index >= 0 ? app->playlist[app->current_index] : NULL;

    for (int i = 1; i < app->playlist_count; i++)
    {
        char* key_path = app->playlist[i];
        char* key_name = (i < app->playlist_names_count) ? app->playlist_names[i] : NULL;
        double key_off = app->cue_offsets != NULL ? app->cue_offsets[i] : 0.0;
        double key_dur = app->cue_durations != NULL ? app->cue_durations[i] : 0.0;
        char* key_cue = app->cue_titles != NULL ? app->cue_titles[i] : NULL;
        int j = i - 1;
        while (j >= 0 && SDL_strcmp(app->playlist[j], key_path) > 0)
        {
            app->playlist[j + 1] = app->playlist[j];
            if (app->cue_offsets != NULL)
            {
                app->cue_offsets[j + 1] = app->cue_offsets[j];
                app->cue_durations[j + 1] = app->cue_durations[j];
                app->cue_titles[j + 1] = app->cue_titles[j];
            }
            if (j + 1 < app->playlist_names_count && j < app->playlist_names_count)
            {
                app->playlist_names[j + 1] = app->playlist_names[j];
            }
            j--;
        }
        app->playlist[j + 1] = key_path;
        if (app->cue_offsets != NULL)
        {
            app->cue_offsets[j + 1] = key_off;
            app->cue_durations[j + 1] = key_dur;
            app->cue_titles[j + 1] = key_cue;
        }
        if (j + 1 < app->playlist_names_count && key_name != NULL)
        {
            app->playlist_names[j + 1] = key_name;
        }
    }

    if (current_path != NULL)
    {
        for (int i = 0; i < app->playlist_count; i++)
        {
            if (SDL_strcmp(app->playlist[i], current_path) == 0)
            {
                app->current_index = i;
                break;
            }
        }
    }

    app_save_playlist(app);
    plugins_notify(app, YIA_EVENT_QUEUE_CHANGED, NULL);
}

/* ---------- DSP 音频处理槽位（解码线程调用，实时约束） ---------- */

void app_register_dsp(struct app_context* app, yia_dsp_fn fn, void* userdata)
{
    if (app == NULL || app->player == NULL)
    {
        return;
    }
    audio_player_set_dsp(app->player, fn, userdata);
}

static void sync_playlist_names(struct app_context* app)
{
    if (app == NULL || app->playlist_count <= app->playlist_names_count)
    {
        return;
    }
    if (app->playlist_names_capacity < app->playlist_count)
    {
        int capacity = app->playlist_count * 2;
        char** grown = (char**)yia_realloc(app->playlist_names, (size_t)capacity * sizeof(char*));
        if (grown == NULL)
        {
            return;   /* 缓存不可用时 UI 回退到逐帧重算 */
        }
        app->playlist_names = grown;
        app->playlist_names_capacity = capacity;
    }
    for (int i = app->playlist_names_count; i < app->playlist_count; i++)
    {
        char name[YIA_APP_TEXT_MAX];
        if (app->cue_titles != NULL && app->cue_titles[i] != NULL)
        {
            SDL_strlcpy(name, app->cue_titles[i], sizeof(name));
        }
        else
        {
            utils_basename_no_ext(app->playlist[i], name, sizeof(name));
            if (name[0] == '\0' && utils_is_url(app->playlist[i]))
            {
                SDL_snprintf(name, sizeof(name), "%s", ui_text("radio"));
            }
        }
        app->playlist_names[i] = yia_strdup(name);
    }
    app->playlist_names_count = app->playlist_count;
}

/* ---------- CUE 分轨元数据（并行数组，与 playlist 同步扩容/移动） ---------- */

/* 扩容到至少 count 项；新项 offset/duration=0、title=NULL */
static void cue_meta_ensure(struct app_context* app, int count)
{
    if (app == NULL || count <= app->cue_meta_capacity)
    {
        return;
    }
    int capacity = count * 2;
    double* offsets = (double*)yia_realloc(app->cue_offsets,
                                           (size_t)capacity * sizeof(double));
    if (offsets == NULL)
    {
        return;
    }
    app->cue_offsets = offsets;
    double* durations = (double*)yia_realloc(app->cue_durations,
                                             (size_t)capacity * sizeof(double));
    if (durations == NULL)
    {
        return;
    }
    app->cue_durations = durations;
    char** titles = (char**)yia_realloc(app->cue_titles,
                                        (size_t)capacity * sizeof(char*));
    if (titles == NULL)
    {
        return;
    }
    app->cue_titles = titles;
    for (int i = app->cue_meta_capacity; i < capacity; i++)
    {
        app->cue_offsets[i] = 0.0;
        app->cue_durations[i] = 0.0;
        app->cue_titles[i] = NULL;
    }
    app->cue_meta_capacity = capacity;
}

static void cue_meta_free(struct app_context* app)
{
    if (app == NULL)
    {
        return;
    }
    for (int i = 0; i < app->playlist_count; i++)
    {
        if (app->cue_titles != NULL && app->cue_titles[i] != NULL)
        {
            yia_free(app->cue_titles[i]);
        }
    }
    yia_free(app->cue_offsets);
    yia_free(app->cue_durations);
    yia_free(app->cue_titles);
    app->cue_offsets = NULL;
    app->cue_durations = NULL;
    app->cue_titles = NULL;
    app->cue_meta_capacity = 0;
}

/* 直接追加一个曲目（path + CUE 元数据）到播放列表 */
static void playlist_append_direct(struct app_context* app, const char* path,
                                   double offset, double duration, const char* title)
{
    if (app == NULL || path == NULL)
    {
        return;
    }
    int count = app->playlist_count;
    char** grown = (char**)yia_realloc(app->playlist, (size_t)(count + 1) * sizeof(char*));
    if (grown == NULL)
    {
        return;
    }
    app->playlist = grown;
    char* copy = yia_strdup(path);
    if (copy == NULL)
    {
        return;
    }
    app->playlist[count] = copy;
    app->playlist_count = count + 1;
    cue_meta_ensure(app, app->playlist_count);
    if (app->cue_offsets != NULL && app->cue_durations != NULL && app->cue_titles != NULL)
    {
        app->cue_offsets[count] = offset;
        app->cue_durations[count] = duration;
        app->cue_titles[count] = (title != NULL && title[0] != '\0') ? yia_strdup(title) : NULL;
    }
}

/* CUE 文件展开为多轨（同一音频文件 + 各轨偏移） */
static void expand_cue(struct app_context* app, const char* cue_path)
{
    struct cue_track* tracks = NULL;
    int count = 0;
    if (utils_cue_parse(cue_path, &tracks, &count) != 0 || count == 0)
    {
        app_show_toast(app, ui_text("toast_cue_failed"));
        yia_free(tracks);
        return;
    }

    /* cue 所在目录（相对路径基准） */
    char dir[YIA_UTILS_MAX_PATH];
    dir[0] = '\0';
    int length = (int)SDL_strlen(cue_path);
    for (int i = length - 1; i >= 0; i--)
    {
        if (cue_path[i] == '/' || cue_path[i] == '\\')
        {
            int copy = SDL_min(i + 1, (int)sizeof(dir) - 1);
            SDL_memcpy(dir, cue_path, (size_t)copy);
            dir[copy] = '\0';
            break;
        }
    }

    int added = 0;
    for (int i = 0; i < count; i++)
    {
        char resolved[YIA_UTILS_MAX_PATH];
        if (dir[0] != '\0')
        {
            utils_join_path(dir, tracks[i].file, resolved, sizeof(resolved));
        }
        else
        {
            SDL_strlcpy(resolved, tracks[i].file, sizeof(resolved));
        }
        /* 区间时长：下一轨偏移 - 本轨；末轨/异常 0=自动（用文件实际时长） */
        double duration = 0.0;
        if (i + 1 < count && tracks[i + 1].offset > tracks[i].offset)
        {
            duration = tracks[i + 1].offset - tracks[i].offset;
        }
        char title[400];
        if (tracks[i].performer[0] != '\0' && tracks[i].title[0] != '\0')
        {
            SDL_snprintf(title, sizeof(title), "%s - %s",
                         tracks[i].performer, tracks[i].title);
        }
        else if (tracks[i].title[0] != '\0')
        {
            SDL_snprintf(title, sizeof(title), "%s", tracks[i].title);
        }
        else
        {
            title[0] = '\0';
        }
        playlist_append_direct(app, resolved, tracks[i].offset, duration, title);
        added++;
    }
    yia_free(tracks);
    if (added > 0)
    {
        sync_playlist_names(app);
        app_show_toast(app, ui_text("toast_cue_added"), added);
    }
}

/* ---------- 下一首预载（切歌异步化） ----------
 * 当前曲目开始播放后，后台线程预打开"下一首"的解码器；
 * 用户切到该曲时主线程直接接管已打开的句柄，避免阻塞在
 * avformat_open_input / find_stream_info / 解码器初始化上（慢盘掉帧的根源）。 */



/* 后台线程：只打开解码器，不触碰 app / player 任何状态 */
static int SDLCALL track_load_thread_func(void* data)
{
    struct track_load_job* job = (struct track_load_job*)data;
    job->result = audio_decoder_open(&job->decoder, job->path);
    SDL_SetAtomicInt(&job->done, 1);
    return job->result;
}

/* 丢弃已完成的预载（join 回收线程；未完成则留给主循环轮询） */
static void cleanup_pending_load(struct app_context* app)
{
    struct track_load_job* job = app->pending_load;
    if (job == NULL || !SDL_GetAtomicInt(&job->done))
    {
        return;
    }
    SDL_WaitThread(job->thread, NULL);   /* join 提供 happens-before：decoder 写入可见 */
    if (job->decoder != NULL)
    {
        if (job->index == next_track_index(app))
        {
            /* 仍是对应"下一首"：注入播放器做无缝接歌（当前曲播完自动续播，零间隙） */
            audio_player_set_next(app->player, job->decoder);
        }
        else
        {
            audio_decoder_close(&job->decoder);
        }
    }
    yia_free(job->path);
    yia_free(job);
    app->pending_load = NULL;
}

/* 按循环模式推断"下一首"；-1 表示无需预载（随机 / 已到末尾 / 单曲循环） */
static int next_track_index(const struct app_context* app)
{
    switch (app->config.loop_mode)
    {
    case APP_LOOP_ONE:
        return -1;   /* 重播当前曲，无预载意义 */
    case APP_LOOP_RANDOM:
        return -1;   /* 随机命中率低，不值得预载 */
    case APP_LOOP_ALL:
        return (app->current_index + 1) % app->playlist_count;
    default:
        if (app->current_index + 1 < app->playlist_count)
        {
            return app->current_index + 1;
        }
        return -1;   /* 顺序模式已到末尾且不循环 */
    }
}

/* 为下一首启动后台预载（同时只允许一个在途任务） */
static void maybe_preload_next(struct app_context* app)
{
    if (app == NULL || app->current_index < 0 || app->playlist_count < 2)
    {
        return;
    }
    if (app->pending_load != NULL)
    {
        return;
    }
    int next = next_track_index(app);
    if (next < 0 || next == app->current_index)
    {
        app->next_preload_index = -1;
        return;
    }

    struct track_load_job* job = (struct track_load_job*)yia_calloc(1, sizeof(struct track_load_job));
    if (job == NULL)
    {
        return;
    }
    job->index = next;
    app->next_preload_index = next;   /* 供手动切歌取回与无缝接歌识别 */
    job->path = yia_strdup(app->playlist[next]);
    if (job->path == NULL)
    {
        yia_free(job);
        return;
    }
    job->thread = SDL_CreateThread(track_load_thread_func, "yia-preload", job);
    if (job->thread == NULL)
    {
        yia_free(job->path);
        yia_free(job);
        return;
    }
    app->pending_load = job;
}

/* ---------- 播放控制 ---------- */

static void update_window_title(const struct app_context* app)
{
    char window_title[512];
    if (app->title[0] != '\0')
    {
        SDL_snprintf(window_title, sizeof(window_title), "yiamusic · %s", app->title);
    }
    else
    {
        SDL_snprintf(window_title, sizeof(window_title), "yiamusic");
    }
    SDL_SetWindowTitle(app->window, window_title);
}

void app_load_track(struct app_context* app, int index, int autoplay)
{
    if (app == NULL || index < 0 || index >= app->playlist_count)
    {
        return;
    }

    const char* path = app->playlist[index];
    struct audio_decoder* decoder = NULL;

    /* 优先接管已完成的预载结果（后台已打开，切歌零阻塞） */
    struct track_load_job* job = app->pending_load;
    if (job != NULL && job->index == index && SDL_GetAtomicInt(&job->done))
    {
        SDL_WaitThread(job->thread, NULL);   /* join：decoder 写入已对主线程可见 */
        decoder = job->decoder;
        app->pending_load = NULL;
        app->next_preload_index = -1;
        yia_free(job->path);
        yia_free(job);
    }

    /* 预载已注入播放器作为无缝下一首：手动切到该曲时取回复用（取消无缝接歌） */
    if (decoder == NULL && app->next_preload_index == index)
    {
        decoder = audio_player_consume_next(app->player);
    }

    if (decoder == NULL)
    {
        /* 无可用预载（预载未完成 / 随机模式等）：同步打开，保证任何情况下可切歌 */
        if (audio_decoder_open(&decoder, path) != 0)
        {
            char name[160];
            utils_basename_no_ext(path, name, sizeof(name));
            app_show_toast(app, ui_text("toast_open_failed"), name);
            return;
        }
    }

    set_track_metadata(app, decoder, path);

    /* CUE 分轨：打开后立即 seek 到轨起始秒 */
    if (app->cue_offsets != NULL && app->cue_offsets[index] > 0.0)
    {
        audio_decoder_seek(decoder, app->cue_offsets[index]);
    }

    /* 加载同名 .lrc 歌词（无则置空，UI 自动隐藏歌词区） */
    if (app->lyrics != NULL)
    {
        lyrics_destroy(app->lyrics);
        app->lyrics = NULL;
    }
    app->lyrics = lyrics_load(path);

    if (audio_player_load(app->player, decoder) != 0)
    {
        audio_decoder_close(&decoder);
        app_show_toast(app, ui_text("toast_play_failed"), app->title);
        return;
    }

    if (!autoplay)
    {
        audio_player_pause(app->player);
    }

    app->ab_active = 0;
    app->ab_start = 0.0;
    app->ab_end = 0.0;

    /* 封面纹理：先释放旧的，再从内嵌封面建 GPU 纹理（与无缝接歌共用） */
    refresh_album_art(app, decoder);

    app->current_index = index;
    audio_fft_reset(app->fft);
    update_window_title(app);

    if (plugins_loaded())
    {
        notify_track_event(app, YIA_EVENT_TRACK_START);
        notify_state_event(app);
    }

    /* 切歌完成后为"下一首"启动后台预载，下次切歌直接接管 */
    maybe_preload_next(app);
}

/* 从解码器提取内嵌封面；GPU 纹理延迟到下一帧开始前创建（渲染中被回调时不能建纹理） */
static void refresh_album_art(struct app_context* app, const struct audio_decoder* decoder)
{
    if (app->album_texture != NULL)
    {
        app->album_texture_pending_destroy = app->album_texture;
        app->album_texture = NULL;
        app->album_texture_w = 0;
        app->album_texture_h = 0;
    }
    if (app->album_pending_rgba != NULL)
    {
        yia_free(app->album_pending_rgba);
        app->album_pending_rgba = NULL;
    }

    int art_w = 0;
    int art_h = 0;
    const unsigned char* rgba = audio_decoder_load_album_art(decoder, &art_w, &art_h);
    if (rgba != NULL && art_w > 0 && art_h > 0)
    {
        size_t bytes = (size_t)art_w * (size_t)art_h * 4u;
        unsigned char* copy = (unsigned char*)yia_malloc(bytes);
        if (copy != NULL)
        {
            SDL_memcpy(copy, rgba, bytes);
            app->album_pending_rgba = copy;
            app->album_pending_w = art_w;
            app->album_pending_h = art_h;
        }
    }
}

/* 在帧开始、命令缓冲获取前应用封面纹理，避免在渲染回调里创建 GPU 纹理失败 */
static void apply_pending_album_art(struct app_context* app)
{
    if (app->album_texture_pending_destroy != NULL)
    {
        render_gpu_destroy_texture(app->renderer,
                                   (SDL_GPUTexture*)app->album_texture_pending_destroy);
        app->album_texture_pending_destroy = NULL;
    }
    if (app->album_pending_rgba != NULL)
    {
        app->album_texture = render_gpu_create_color_texture(
            app->renderer, app->album_pending_w, app->album_pending_h,
            app->album_pending_rgba);
        if (app->album_texture != NULL)
        {
            app->album_texture_w = app->album_pending_w;
            app->album_texture_h = app->album_pending_h;
        }
        yia_free(app->album_pending_rgba);
        app->album_pending_rgba = NULL;
    }
}

void app_add_paths(struct app_context* app, const char* const* paths, int count, int autoplay_first)
{
    if (app == NULL || paths == NULL || count <= 0)
    {
        return;
    }

    int before = app->playlist_count;
    for (int i = 0; i < count; i++)
    {
        if (utils_path_is_cue(paths[i]))
        {
            expand_cue(app, paths[i]);
        }
        else if (!playlist_has_path(app, paths[i]))
        {
            utils_scan_add_path(paths[i], &app->playlist, &app->playlist_count);
        }
    }
    cue_meta_ensure(app, app->playlist_count);

    int added = app->playlist_count - before;
    sync_playlist_names(app);
    if (added > 0)
    {
        app_show_toast(app, ui_text("toast_added"), added);
        if (autoplay_first && app->current_index < 0)
        {
            app_load_track(app, before, 1);
        }
    }
    else
    {
        app_show_toast(app, ui_text("toast_no_audio_found"));
    }
}

/* ---------- 播放列表持久化（m3u8） ---------- */

/* 保存当前列表为 m3u8（exe 同目录 yiamusic_playlist.m3u8，绝对路径写入） */
static void app_save_playlist(struct app_context* app)
{
    if (app == NULL || app->playlist_count == 0)
    {
        app_show_toast(app, ui_text("toast_playlist_empty"));
        return;
    }
    const char* base_path = SDL_GetBasePath();
    if (base_path == NULL)
    {
        app_show_toast(app, ui_text("toast_no_save_dir"));
        return;
    }
    char save_path[YIA_UTILS_MAX_PATH];
    SDL_snprintf(save_path, sizeof(save_path), "%syiamusic_playlist.m3u8", base_path);
    char tmp_path[YIA_UTILS_MAX_PATH];
    SDL_snprintf(tmp_path, sizeof(tmp_path), "%syiamusic_playlist.m3u8.tmp", base_path);

    /* 原子写：先写临时文件再改名，避免崩溃/断电留下半截清单 */
    SDL_IOStream* io = SDL_IOFromFile(tmp_path, "w");
    if (io == NULL)
    {
        LOG_ERROR("app: 保存播放列表失败: %s", SDL_GetError());

        app_show_toast(app, ui_text("toast_save_failed"));
        return;
    }
    SDL_WriteIO(io, "#EXTM3U\n", 8);
    int unique_count = 0;
    for (int i = 0; i < app->playlist_count; i++)
    {
        int duplicate = 0;
        for (int j = 0; j < i; j++)
        {
            if (app->playlist[j] != NULL && app->playlist[i] != NULL &&
                playlist_path_same(app->playlist[j], app->playlist[i]))
            {
                duplicate = 1;
                break;
            }
        }
        if (duplicate) continue;

        const char* name = (app->playlist_names != NULL && app->playlist_names[i] != NULL)
                               ? app->playlist_names[i]
                               : app->playlist[i];
        char line[YIA_UTILS_MAX_PATH + 128];
        if (app->cue_offsets != NULL && app->cue_offsets[i] > 0.0)
        {
            char meta_line[YIA_UTILS_MAX_PATH + 480];
            const char* cue_title = (app->cue_titles != NULL && app->cue_titles[i] != NULL)
                                        ? app->cue_titles[i] : "";
            SDL_snprintf(meta_line, sizeof(meta_line), "#YIA-OFFSET:%.2f:%.2f:%s\n",
                         app->cue_offsets[i], app->cue_durations[i], cue_title);
            SDL_WriteIO(io, meta_line, SDL_strlen(meta_line));
        }
        int written = SDL_snprintf(line, sizeof(line), "#EXTINF:-1,%s\n%s\n", name, app->playlist[i]);
        if (written > 0)
        {
            SDL_WriteIO(io, line, (size_t)written);
            unique_count++;
        }
    }
    SDL_CloseIO(io);
    if (!SDL_RenamePath(tmp_path, save_path))
    {
        LOG_ERROR("app: 播放列表改名失败: %s", SDL_GetError());
        SDL_RemovePath(tmp_path);   /* 清理残留临时文件 */

        app_show_toast(app, ui_text("toast_save_failed"));
        return;
    }
    LOG_INFO("app: 已保存播放列表（%d 首，去重后 %d）-> %s", app->playlist_count, unique_count, save_path);

    app_show_toast(app, ui_text("toast_saved"), unique_count);
}

void app_remove_track(struct app_context* app, int index)
{
    if (app == NULL || index < 0 || index >= app->playlist_count)
    {
        return;
    }

    /* 预载目标恰为被删曲目：先回收后台线程，避免其索引随列表收缩失效 */
    if (app->pending_load != NULL && app->pending_load->index == index)
    {
        struct track_load_job* job = app->pending_load;
        SDL_WaitThread(job->thread, NULL);
        if (job->decoder != NULL)
        {
            audio_decoder_close(&job->decoder);
        }
        yia_free(job->path);
        yia_free(job);
        app->pending_load = NULL;
    }
    /* 被删曲目已作为无缝下一首注入播放器：取消接歌 */
    if (app->next_preload_index == index)
    {
        audio_player_set_next(app->player, NULL);
        app->next_preload_index = -1;
    }

    int was_current = (index == app->current_index);

    /* 释放路径与显示名，收缩列表 */
    yia_free(app->playlist[index]);
    if (app->playlist_names != NULL && app->playlist_names[index] != NULL)
    {
        yia_free(app->playlist_names[index]);
    }
    size_t tail = (size_t)(app->playlist_count - index - 1) * sizeof(char*);
    memmove(&app->playlist[index], &app->playlist[index + 1], tail);
    if (app->playlist_names != NULL)
    {
        memmove(&app->playlist_names[index], &app->playlist_names[index + 1], tail);
    }
    app->playlist_count--;

    if (was_current)
    {
        /* 删除正在播放的曲目：卸载解码器并复位播放状态 */
        audio_player_unload(app->player);
        app->current_index = -1;
        app->cached_duration = -1.0;
        app->next_preload_index = -1;
        if (app->lyrics != NULL)
        {
            lyrics_destroy(app->lyrics);
            app->lyrics = NULL;
        }
        app_show_toast(app, ui_text("toast_removed_current"));
    }
    else if (index < app->current_index)
    {
        app->current_index--;
        if (app->next_preload_index > index)
        {
            app->next_preload_index--;
        }
    }

    app_save_playlist(app);
}

/* 解析 m3u8 并加入列表：绝对路径直接用；相对路径基于 m3u8 所在目录拼接 */
static void app_add_m3u8(struct app_context* app, const char* m3u8_path)
{
    if (app == NULL || m3u8_path == NULL)
    {
        return;
    }
    SDL_IOStream* io = SDL_IOFromFile(m3u8_path, "rb");
    if (io == NULL)
    {
        LOG_ERROR("app: 无法打开播放列表 %s: %s", m3u8_path, SDL_GetError());

        app_show_toast(app, ui_text("toast_open_playlist_failed"));
        return;
    }
    Sint64 file_size = SDL_GetIOSize(io);
    if (file_size <= 0 || file_size > 4 * 1024 * 1024)
    {
        SDL_CloseIO(io);
        app_show_toast(app, ui_text("toast_playlist_invalid"));
        return;
    }
    char* buffer = (char*)yia_malloc((size_t)file_size + 1);
    if (buffer == NULL)
    {
        SDL_CloseIO(io);
        app_show_toast(app, ui_text("toast_oom"));
        return;
    }
    size_t read_bytes = SDL_ReadIO(io, buffer, (size_t)file_size);
    SDL_CloseIO(io);
    buffer[read_bytes] = '\0';

    /* 提取 m3u8 所在目录（相对路径的基准） */
    char dir[YIA_UTILS_MAX_PATH];
    dir[0] = '\0';
    {
        int length = (int)SDL_strlen(m3u8_path);
        int last_slash = -1;
        for (int i = length - 1; i >= 0; i--)
        {
            if (m3u8_path[i] == '/' || m3u8_path[i] == '\\')
            {
                last_slash = i;
                break;
            }
        }
        if (last_slash >= 0)
        {
            int copy = SDL_min(last_slash + 1, (int)sizeof(dir) - 1);
            SDL_memcpy(dir, m3u8_path, (size_t)copy);
            dir[copy] = '\0';
        }
    }

    /* 收集非注释行（音频路径） */
    char** found = NULL;
    int found_count = 0;
    int found_capacity = 0;
    double* found_offsets = NULL;
    double* found_durations = NULL;
    char** found_titles = NULL;
    int found_meta_count = 0;
    int found_meta_capacity = 0;
    double pending_offset = 0.0;
    double pending_duration = 0.0;
    char pending_title[400];
    pending_title[0] = '\0';
    char* line = buffer;
    while (line != NULL && *line != '\0')
    {
        char* next = SDL_strchr(line, '\n');
        if (next != NULL)
        {
            *next = '\0';
            next++;
        }
        int length = (int)SDL_strlen(line);
        while (length > 0 && (line[length - 1] == '\r' || line[length - 1] == ' ' || line[length - 1] == '\t'))
        {
            line[--length] = '\0';
        }
        if (length > 0 && SDL_strncmp(line, "#YIA-OFFSET:", 12) == 0)
        {
            /* 恢复 CUE 分轨元数据：offset:duration:title */
            char* p = line + 12;
            char* colon1 = SDL_strchr(p, ':');
            char* colon2 = colon1 != NULL ? SDL_strchr(colon1 + 1, ':') : NULL;
            if (colon1 != NULL && colon2 != NULL)
            {
                pending_offset = SDL_atof(p);
                pending_duration = SDL_atof(colon1 + 1);
                SDL_strlcpy(pending_title, colon2 + 1, sizeof(pending_title));
            }
        }
        else if (length > 0 && line[0] != '#')
        {
            int is_absolute = (line[0] == '/' || line[0] == '\\') ||
                              (length >= 3 && line[1] == ':' && (line[2] == '/' || line[2] == '\\'));
            char resolved[YIA_UTILS_MAX_PATH];
            if (is_absolute)
            {
                SDL_strlcpy(resolved, line, sizeof(resolved));
            }
            else if (dir[0] != '\0')
            {
                utils_join_path(dir, line, resolved, sizeof(resolved));
            }
            else
            {
                SDL_strlcpy(resolved, line, sizeof(resolved));
            }
            if (utils_path_is_audio(resolved))
            {
                if (found_count >= found_capacity)
                {
                    int new_capacity = found_capacity == 0 ? 8 : found_capacity * 2;
                    char** grown = (char**)yia_realloc(found, (size_t)new_capacity * sizeof(char*));
                    if (grown == NULL)
                    {
                        break;
                    }
                    found = grown;
                    found_capacity = new_capacity;
                }
                found[found_count] = yia_strdup(resolved);
                if (found[found_count] != NULL)
                {
                    if (found_meta_count >= found_meta_capacity)
                    {
                        int new_meta_capacity = found_meta_capacity == 0 ? 8 : found_meta_capacity * 2;
                        double* grown_off = (double*)yia_realloc(
                            found_offsets, (size_t)new_meta_capacity * sizeof(double));
                        if (grown_off != NULL)
                        {
                            found_offsets = grown_off;
                        }
                        double* grown_dur = (double*)yia_realloc(
                            found_durations, (size_t)new_meta_capacity * sizeof(double));
                        if (grown_dur != NULL)
                        {
                            found_durations = grown_dur;
                        }
                        char** grown_tit = (char**)yia_realloc(
                            found_titles, (size_t)new_meta_capacity * sizeof(char*));
                        if (grown_tit != NULL)
                        {
                            found_titles = grown_tit;
                        }
                        found_meta_capacity = new_meta_capacity;
                    }
                    if (found_offsets != NULL && found_durations != NULL && found_titles != NULL)
                    {
                        found_offsets[found_meta_count] = pending_offset;
                        found_durations[found_meta_count] = pending_duration;
                        found_titles[found_meta_count] = (pending_title[0] != '\0')
                                                             ? yia_strdup(pending_title) : NULL;
                    }
                    found_meta_count++;
                    pending_offset = 0.0;
                    pending_duration = 0.0;
                    pending_title[0] = '\0';
                    found_count++;
                }
            }
        }
        line = next;
    }
    SDL_free(buffer);

    if (found_count > 0)
    {
        for (int i = 0; i < found_count; i++)
        {
            double offset = (found_offsets != NULL) ? found_offsets[i] : 0.0;
            double duration = (found_durations != NULL) ? found_durations[i] : 0.0;
            const char* title = (found_titles != NULL) ? found_titles[i] : NULL;
            if (!playlist_has_path(app, found[i]))
            {
                playlist_append_direct(app, found[i], offset, duration, title);
            }
        }
        sync_playlist_names(app);
        if (app->current_index < 0 && app->playlist_count > 0)
        {
            app_load_track(app, 0, 1);
        }
    }
    for (int i = 0; i < found_count; i++)
    {
        yia_free(found[i]);
        if (found_titles != NULL && found_titles[i] != NULL)
        {
            yia_free(found_titles[i]);
        }
    }
    yia_free(found);
    yia_free(found_offsets);
    yia_free(found_durations);
    yia_free(found_titles);
    if (found_count == 0)
    {
        app_show_toast(app, ui_text("toast_no_playable"));
    }
}

void app_next_track(struct app_context* app, int auto_advance)
{
    if (app == NULL || app->playlist_count == 0)
    {
        return;
    }

    switch (app->config.loop_mode)
    {
    case APP_LOOP_ONE:
        if (auto_advance)
        {
            /* 单曲循环：重播当前曲目 */
            app_load_track(app, app->current_index, 1);
        }
        else
        {
            app_load_track(app, (app->current_index + 1) % app->playlist_count, 1);
        }
        break;

    case APP_LOOP_ALL:
        app_load_track(app, (app->current_index + 1) % app->playlist_count, 1);
        break;

    case APP_LOOP_RANDOM:
    {
        if (app->playlist_count == 1)
        {
            app_load_track(app, app->current_index, 1);
            break;
        }
        int next = app->current_index;
        while (next == app->current_index)
        {
            next = SDL_rand(app->playlist_count);
        }
        app_load_track(app, next, 1);
        break;
    }

    case APP_LOOP_OFF:
    default:
        if (app->current_index + 1 < app->playlist_count)
        {
            app_load_track(app, app->current_index + 1, 1);
        }
        else if (auto_advance)
        {
            /* 列表播完：停在最后一首结尾 */
            audio_player_pause(app->player);
            app_show_toast(app, ui_text("toast_playlist_done"));
        }
        else
        {
            app_load_track(app, 0, 1);
        }
        break;
    }
}

void app_prev_track(struct app_context* app)
{
    if (app == NULL || app->playlist_count == 0)
    {
        return;
    }

    /* 播放超过 3 秒时回到本曲开头 */
    if (audio_player_get_position(app->player) > 3.0)
    {
        app_seek_to(app, 0.0);
        return;
    }

    int index = app->current_index - 1;
    if (index < 0)
    {
        index = app->config.loop_mode == APP_LOOP_OFF ? 0 : app->playlist_count - 1;
    }
    app_load_track(app, index, 1);
}

void app_toggle_pause(struct app_context* app)
{
    if (app == NULL || app->current_index < 0)
    {
        if (app != NULL && app->playlist_count > 0)
        {
            app_load_track(app, 0, 1);
        }
        return;
    }

    enum audio_play_state state = audio_player_get_state(app->player);
    if (state == AUDIO_STATE_PLAYING)
    {
        audio_player_pause(app->player);
        app_show_toast(app, ui_text("toast_paused"));
    }
    else
    {
        audio_player_play(app->player);
        app_show_toast(app, ui_text("toast_resumed"));
    }
    app_notify_activity(app);
    if (plugins_loaded())
    {
        notify_state_event(app);
    }
}

void app_seek_to(struct app_context* app, double seconds)
{
    if (app == NULL || app->current_index < 0)
    {
        return;
    }
    double duration = app->cached_duration;
    if (duration < 0.0)
    {
        duration = audio_player_get_duration(app->player);
        app->cached_duration = duration;
    }
    if (duration > 0.0)
    {
        double limit = duration > 0.35 ? duration - 0.35 : 0.0;
        seconds = SDL_clamp(seconds, 0.0, limit);
    }
    audio_player_seek(app->player, seconds);
    if (plugins_loaded())
    {
        plugins_notify(app, YIA_EVENT_SEEK, &seconds);
    }
}

/* ---------- 收藏曲目（持久化 exe 同目录 yiamusic.favorites，一行一个路径） ---------- */

static void favorites_save(const struct app_context* app)
{
    const char* base_path = SDL_GetBasePath();
    if (base_path == NULL)
    {
        return;
    }
    char favorites_path[YIA_UTILS_MAX_PATH];
    SDL_snprintf(favorites_path, sizeof(favorites_path), "%syiamusic.favorites", base_path);

    SDL_IOStream* io = SDL_IOFromFile(favorites_path, "w");
    if (io == NULL)
    {
        return;
    }
    for (int i = 0; i < app->favorites_count; i++)
    {
        size_t length = SDL_strlen(app->favorites[i]);
        SDL_WriteIO(io, app->favorites[i], length);
        SDL_WriteIO(io, "\n", 1);
    }
    SDL_CloseIO(io);
}

static void favorites_load(struct app_context* app)
{
    const char* base_path = SDL_GetBasePath();
    if (base_path == NULL)
    {
        return;
    }
    char favorites_path[YIA_UTILS_MAX_PATH];
    SDL_snprintf(favorites_path, sizeof(favorites_path), "%syiamusic.favorites", base_path);

    size_t size = 0;
    char* text = SDL_LoadFile(favorites_path, &size);
    if (text == NULL)
    {
        return;
    }
    text[size] = 0;

    char* cursor = text;
    while (*cursor != '\0')
    {
        char* line_end = SDL_strchr(cursor, '\n');
        int length = line_end != NULL ? (int)(line_end - cursor) : (int)SDL_strlen(cursor);
        while (length > 0 && (cursor[length - 1] == '\r' || cursor[length - 1] == ' '))
        {
            length--;
        }
        if (length > 0)
        {
            char* copy = yia_malloc((size_t)length + 1);
            if (copy != NULL)
            {
                SDL_memcpy(copy, cursor, (size_t)length);
                copy[length] = 0;
                char** grown = (char**)yia_realloc(app->favorites,
                                                   (size_t)(app->favorites_count + 1) * sizeof(char*));
                if (grown != NULL)
                {
                    app->favorites = grown;
                    app->favorites[app->favorites_count] = copy;
                    app->favorites_count++;
                }
                else
                {
                    yia_free(copy);
                }
            }
        }
        cursor = line_end != NULL ? line_end + 1 : NULL;
    }
    SDL_free(text);

    if (app->favorites_count > 0)
    {
        LOG_INFO("app: 已加载 %d 首收藏曲目", app->favorites_count);
    }
}

int app_is_favorite(const struct app_context* app, int index)
{
    if (app == NULL || index < 0 || index >= app->playlist_count)
    {
        return 0;
    }
    for (int i = 0; i < app->favorites_count; i++)
    {
        if (SDL_strcmp(app->favorites[i], app->playlist[index]) == 0)
        {
            return 1;
        }
    }
    return 0;
}

void app_toggle_favorite_index(struct app_context* app, int index)
{
    if (app == NULL || index < 0 || index >= app->playlist_count)
    {
        return;
    }
    const char* path = app->playlist[index];
    int found = -1;
    for (int i = 0; i < app->favorites_count; i++)
    {
        if (SDL_strcmp(app->favorites[i], path) == 0)
        {
            found = i;
            break;
        }
    }

    if (found >= 0)
    {
        yia_free(app->favorites[found]);
        SDL_memmove(&app->favorites[found], &app->favorites[found + 1],
                    (size_t)(app->favorites_count - found - 1) * sizeof(char*));
        app->favorites_count--;
        favorites_save(app);
        app_show_toast(app, ui_text("toast_unfavorited"));
        plugins_notify(app, YIA_EVENT_FAVORITE_CHANGED, &index);
        return;
    }

    char* copy = yia_strdup(path);
    char** grown = (char**)yia_realloc(app->favorites,
                                       (size_t)(app->favorites_count + 1) * sizeof(char*));
    if (copy == NULL || grown == NULL)
    {
        yia_free(copy);
        return;
    }
    app->favorites = grown;
    app->favorites[app->favorites_count] = copy;
    app->favorites_count++;
    favorites_save(app);
    app_show_toast(app, ui_text("toast_favorited"));
    plugins_notify(app, YIA_EVENT_FAVORITE_CHANGED, &index);
}

void app_toggle_favorite(struct app_context* app)
{
    if (app != NULL)
    {
        app_toggle_favorite_index(app, app->current_index);
    }
}

/* ---------- 歌词偏移（[ / ] 键 ±0.5 秒，正值歌词提前） ---------- */

void app_cycle_lyrics_offset(struct app_context* app, int direction)
{
    if (app == NULL)
    {
        return;
    }
    app->lyrics_offset = SDL_clamp(app->lyrics_offset + (double)direction * 0.5, -10.0, 10.0);
    app_show_toast(app, ui_text("toast_lyrics_offset"), app->lyrics_offset);
}

/* ---------- A-B 循环 / 睡眠定时 ---------- */

void app_toggle_ab(struct app_context* app)
{
    if (app == NULL)
    {
        return;
    }

    /* 区域激活时再按 A = 清除 */
    if (app->ab_active)
    {
        app->ab_active = 0;
        app->ab_start = 0.0;
        app->ab_end = 0.0;
        app_show_toast(app, ui_text("toast_ab_cleared"));
        return;
    }

    app->ab_start = app->cached_position;
    app->ab_end = -1.0;
    app->ab_active = 1;
    app_show_toast(app, ui_text("toast_ab_start"),
                  utils_format_time_buffer(app->ab_start));
}

void app_set_ab_end(struct app_context* app)
{
    if (app == NULL)
    {
        return;
    }
    if (!app->ab_active)
    {
        app_show_toast(app, ui_text("toast_ab_need_a"));
        return;
    }
    if (app->ab_end >= 0.0)
    {
        app->ab_active = 0;
        app->ab_start = 0.0;
        app->ab_end = 0.0;
        app_show_toast(app, ui_text("toast_ab_cleared"));
        return;
    }
    if (app->cached_position <= app->ab_start + 0.5)
    {
        app_show_toast(app, ui_text("toast_ab_end_early"));
        return;
    }

    app->ab_end = app->cached_position;
    app_show_toast(app, ui_text("toast_ab_set"),
                  utils_format_time_buffer(app->ab_start),
                  utils_format_time_buffer(app->ab_end));
}

/* 睡眠定时档位（T 键轮换：关 -> 15 -> 30 -> 60 -> 关） */
static const int g_sleep_steps[] = { 0, 15, 30, 60 };
#define SLEEP_STEP_COUNT ((int)(sizeof(g_sleep_steps) / sizeof(g_sleep_steps[0])))

void app_cycle_sleep(struct app_context* app)
{
    if (app == NULL)
    {
        return;
    }

    int index = 0;
    for (int i = 0; i < SLEEP_STEP_COUNT; i++)
    {
        if (g_sleep_steps[i] == app->sleep_minutes)
        {
            index = i;
            break;
        }
    }
    index = (index + 1) % SLEEP_STEP_COUNT;
    app->sleep_minutes = g_sleep_steps[index];

    if (app->sleep_minutes == 0)
    {
        app->sleep_deadline = 0.0;
        app_show_toast(app, ui_text("toast_sleep_cancelled"));
    }
    else
    {
        app->sleep_deadline = utils_monotonic_seconds() + (double)app->sleep_minutes * 60.0;
        app_show_toast(app, ui_text("toast_sleep_set"), app->sleep_minutes);
    }
}

void app_cycle_loop_mode(struct app_context* app)
{
    if (app == NULL)
    {
        return;
    }
    app->config.loop_mode = (enum app_loop_mode)((app->config.loop_mode + 1) % APP_LOOP_MODE_COUNT);
    app_show_toast(app, ui_text("toast_loop"), loop_mode_text((int)app->config.loop_mode));
}

/* 倍速档位表（逗号/句号键切换） */
static const float speed_steps[] = { 0.75f, 1.0f, 1.25f, 1.5f, 2.0f };
#define SPEED_STEP_COUNT ((int)(sizeof(speed_steps) / sizeof(speed_steps[0])))

void app_cycle_speed(struct app_context* app, int direction)
{
    if (app == NULL)
    {
        return;
    }
    float current = audio_player_get_speed(app->player);
    int index = 1;
    for (int i = 0; i < SPEED_STEP_COUNT; i++)
    {
        if (SDL_fabsf(speed_steps[i] - current) < 0.01f)
        {
            index = i;
            break;
        }
    }
    index = SDL_clamp(index + direction, 0, SPEED_STEP_COUNT - 1);
    audio_player_set_speed(app->player, speed_steps[index]);
    app_show_toast(app, ui_text("toast_speed"), speed_steps[index]);
    float speed = speed_steps[index];
    plugins_notify(app, YIA_EVENT_SPEED_CHANGED, &speed);
}

/* 主题背景过渡（280ms）：从上一次显示色插值到新主题色 */
static float g_bg_cur_top[3];
static float g_bg_cur_bottom[3];
static float g_bg_from_top[3];
static float g_bg_from_bottom[3];
static float g_bg_target_top[3];
static float g_bg_target_bottom[3];
static int g_bg_ready;
static int g_bg_transition;
static double g_bg_blend;

static void update_background_transition(struct app_context* app, double dt)
{
    if (!g_bg_transition || app == NULL || app->renderer == NULL)
    {
        return;
    }
    g_bg_blend += dt / 0.28;
    if (g_bg_blend < 0.0)
    {
        g_bg_blend = 0.0;
    }
    double t = g_bg_blend >= 1.0 ? 1.0 : g_bg_blend;
    float e = (float)(t * t * (3.0 - 2.0 * t));
    for (int i = 0; i < 3; i++)
    {
        g_bg_cur_top[i] = g_bg_from_top[i] + (g_bg_target_top[i] - g_bg_from_top[i]) * e;
        g_bg_cur_bottom[i] = g_bg_from_bottom[i] + (g_bg_target_bottom[i] - g_bg_from_bottom[i]) * e;
    }
    render_gpu_set_background_colors(app->renderer, g_bg_cur_top, g_bg_cur_bottom);
    if (g_bg_blend >= 1.0)
    {
        g_bg_transition = 0;
    }
}

/* 主题 → 背景管线：清屏色 + 星空渐变上下端（背景 shader 整屏覆盖，必须同时更新） */
static void apply_theme_background(struct app_context* app)
{
    if (app == NULL || app->renderer == NULL)
    {
        return;
    }
    render_gpu_set_background_color(app->renderer, theme_get_color(YIA_COLOR_BG));

    const float* top = theme_get_color(YIA_COLOR_BG_TOP);
    const float* bottom = theme_get_color(YIA_COLOR_BG_BOTTOM);
    for (int i = 0; i < 3; i++)
    {
        g_bg_target_top[i] = top[i];
        g_bg_target_bottom[i] = bottom[i];
    }
    if (!g_bg_ready)
    {
        for (int i = 0; i < 3; i++)
        {
            g_bg_cur_top[i] = g_bg_target_top[i];
            g_bg_cur_bottom[i] = g_bg_target_bottom[i];
        }
        g_bg_ready = 1;
        g_bg_transition = 0;
        render_gpu_set_background_colors(app->renderer, g_bg_cur_top, g_bg_cur_bottom);
    }
    else
    {
        for (int i = 0; i < 3; i++)
        {
            g_bg_from_top[i] = g_bg_cur_top[i];
            g_bg_from_bottom[i] = g_bg_cur_bottom[i];
        }
        g_bg_blend = 0.0;
        g_bg_transition = 1;
    }

    /* 浅色主题：背景渐变用满亮度，并关闭星空/流星/星云（白星点在浅底不可见） */
    int light = theme_current_is_light();
    render_gpu_set_background_scale(app->renderer, light ? 1.0f : 0.55f);
    if (light)
    {
        render_gpu_set_starfield(app->renderer, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    }
    else
    {
        render_gpu_set_starfield(app->renderer,
                                 app->config.stars_enabled ? app->config.stars_density : 0.0f,
                                 app->config.stars_twinkle,
                                 app->config.stars_speed,
                                 app->config.stars_enabled ? app->config.stars_brightness : 0.0f,
                                 app->config.stars_enabled ? app->config.stars_meteor : 0.0f,
                                 app->config.stars_enabled ? app->config.stars_nebula : 0.0f);
    }
}


void app_cycle_theme(struct app_context* app)
{    if (app == NULL)
    {
        return;
    }
    int index = theme_cycle();
    app->config.theme = index;   /* 保持 config 与当前主题同步（退出时落盘） */
    apply_theme_background(app);
    app_show_toast(app, "%s: %s", theme_get_text("theme"), theme_name());
    plugins_notify(app, YIA_EVENT_CONFIG_RELOAD, NULL);
}

void app_set_theme(struct app_context* app, int index)
{
    if (app == NULL || index < 0 || index >= theme_count())
    {
        return;
    }
    theme_set(index);
    app->config.theme = index;
    apply_theme_background(app);
    plugins_notify(app, YIA_EVENT_CONFIG_RELOAD, NULL);
}

void app_toggle_desktop_lyrics(struct app_context* app)
{
    if (app == NULL)
    {
        return;
    }
    if (app->desktop_lyrics == NULL)
    {
        app->desktop_lyrics = desktop_lyrics_create(app->config.font_path);
    }
    if (app->desktop_lyrics == NULL)
    {
        LOG_WARN("app: 桌面歌词窗口创建失败");
        return;
    }
    int visible = desktop_lyrics_visible(app->desktop_lyrics);
    desktop_lyrics_set_visible(app->desktop_lyrics, !visible);
    app->config.desktop_lyrics = !visible;
    LOG_INFO("app: 桌面歌词 %s", visible ? "关" : "开");
    app_show_toast(app, "%s: %s", theme_get_text("desktop_lyrics"),
                   theme_get_text(visible ? "off" : "on"));
}

void app_cycle_visual_style(struct app_context* app)
{
    if (app == NULL)
    {
        return;
    }
    int total = APP_VISUAL_STYLE_COUNT + app->plugin_style_count;
    if (total <= 0)
    {
        return;
    }
    int next = ((int)app->config.visual_style + 1) % total;
    app->config.visual_style = (enum app_visual_style)next;
    if (next >= APP_VISUAL_STYLE_COUNT && next < APP_VISUAL_STYLE_COUNT + app->plugin_style_count)
    {
        char msg[96];
        SDL_snprintf(msg, sizeof(msg), ui_text("toast_effect_plugin"),
                     app->plugin_styles[next - APP_VISUAL_STYLE_COUNT].name);
        app_show_toast(app, "%s", msg);
    }
    else
    {
        app_show_toast(app, ui_text("toast_effect"), visual_style_text((int)app->config.visual_style));
    }
}

void app_adjust_volume(struct app_context* app, float delta)
{
    if (app == NULL)
    {
        return;
    }
    app->volume = SDL_clamp(app->volume + delta, 0.0f, 1.0f);
    audio_player_set_volume(app->player, app->volume);
    app_show_toast(app, ui_text("toast_volume"), (int)(app->volume * 100.0f + 0.5f));
    if (plugins_loaded())
    {
        notify_volume_event(app);
    }
}

void app_toggle_mute(struct app_context* app)
{
    if (app == NULL)
    {
        return;
    }
    if (app->volume > 0.0f)
    {
        app->volume_before_mute = app->volume;
        app->volume = 0.0f;
        app_show_toast(app, ui_text("toast_muted"));
    }
    else
    {
        app->volume = app->volume_before_mute > 0.0f ? app->volume_before_mute : 0.8f;
        app_show_toast(app, ui_text("toast_volume"), (int)(app->volume * 100.0f + 0.5f));
    }
    audio_player_set_volume(app->player, app->volume);
    if (plugins_loaded())
    {
        notify_volume_event(app);
    }
}

/* ---------- EQ 预设持久化（exe 目录 eq_presets.cfg） ----------
 * 每行：name|g0|g1|...|g9|preamp（UTF-8；名字不含 '|' 与换行）。
 * 仅 save/load/count/name 时读写文件，无常驻状态。 */

static char* eq_presets_read_all(const char* path, size_t* out_len)
{
    SDL_IOStream* io = SDL_IOFromFile(path, "rb");
    if (io == NULL)
    {
        return NULL;
    }
    Sint64 size = SDL_GetIOSize(io);
    if (size <= 0 || size > (Sint64)(1 << 20))
    {
        SDL_CloseIO(io);
        return NULL;
    }
    char* data = (char*)yia_malloc((size_t)size + 2);
    if (data == NULL)
    {
        SDL_CloseIO(io);
        return NULL;
    }
    size_t got = (size_t)SDL_ReadIO(io, data, (size_t)size);
    SDL_CloseIO(io);
    data[got] = '\0';
    data[got + 1] = '\0';
    if (out_len != NULL)
    {
        *out_len = got;
    }
    return data;
}

/* name 是否合法（非空、不含分隔符/换行） */
static int eq_preset_name_ok(const char* name)
{
    if (name == NULL || name[0] == '\0')
    {
        return 0;
    }
    for (const char* c = name; *c != '\0'; c++)
    {
        if (*c == '|' || *c == '\n' || *c == '\r')
        {
            return 0;
        }
    }
    return 1;
}

static void eq_presets_path(struct app_context* app, char* out, size_t out_size)
{
    (void)app;
    const char* base = SDL_GetBasePath();
    if (base == NULL)
    {
        out[0] = '\0';
        return;
    }
    SDL_snprintf(out, out_size, "%seq_presets.cfg", base);
}

static void app_seed_eq_presets(void)
{
    const char* base = SDL_GetBasePath();
    if (base == NULL)
    {
        return;
    }
    char path[1024];
    SDL_snprintf(path, sizeof(path), "%seq_presets.cfg", base);
    SDL_IOStream* existing = SDL_IOFromFile(path, "rb");
    if (existing != NULL)
    {
        SDL_CloseIO(existing);
        return;
    }
    /* 首次运行写入 5 个内置预设（格式：name|g0..g9|preamp，每行一个） */
    static const char preset_text[] =
        "平直|0|0|0|0|0|0|0|0|0|0|1.0\n"
        "流行|2|3|2|0|-1|-1|0|2|3|2|1.0\n"
        "摇滚|4|3|1|-1|-2|-1|1|2|3|4|1.0\n"
        "人声|-2|-1|1|3|4|4|2|0|-1|-2|1.0\n"
        "夜间|2|2|1|0|0|-1|-2|-3|-3|-4|1.0\n";
    SDL_IOStream* io = SDL_IOFromFile(path, "wb");
    if (io != NULL)
    {
        SDL_WriteIO(io, preset_text, sizeof(preset_text) - 1);
        SDL_CloseIO(io);
        LOG_INFO("app: 已写入内置 EQ 预设 5 个");
    }
}

int app_eq_preset_save(struct app_context* app, const char* name)
{
    if (app == NULL || !eq_preset_name_ok(name))
    {
        return 0;
    }
    float gain[YIA_EQ_BAND_COUNT] = { 0.0f };
    float preamp = 0.0f;
    audio_player_get_eq_gain(app->player, gain, &preamp);

    char line[512];
    int off = SDL_snprintf(line, sizeof(line), "%s", name);
    for (int i = 0; i < YIA_EQ_BAND_COUNT; i++)
    {
        off += SDL_snprintf(line + off, sizeof(line) - (size_t)off, "|%.2f", gain[i]);
    }
    SDL_snprintf(line + off, sizeof(line) - (size_t)off, "|%.2f\n", preamp);

    char path[YIA_UTILS_MAX_PATH];
    eq_presets_path(app, path, sizeof(path));
    if (path[0] == '\0')
    {
        return 0;
    }

    /* 读旧文件，替换同名行（无则追加） */
    size_t len = 0;
    char* old = eq_presets_read_all(path, &len);
    size_t new_len = len + SDL_strlen(line) + 1;
    char* data = (char*)yia_malloc(new_len + 2);
    if (data == NULL)
    {
        yia_free(old);
        return 0;
    }
    size_t pos = 0;
    if (old != NULL)
    {
        size_t line_len = SDL_strlen(line);
        char* src = old;
        int replaced = 0;
        while (src < old + len)
        {
            char* nl = SDL_strchr(src, '\n');
            size_t seg = (nl != NULL) ? (size_t)(nl - src) : (size_t)(old + len - src);
            int is_match = (seg == line_len - 1) && SDL_strncmp(src, line, seg) == 0;
            if (!is_match)
            {
                SDL_memcpy(data + pos, src, seg);
                pos += seg;
                if (nl != NULL)
                {
                    data[pos++] = '\n';
                }
            }
            else
            {
                replaced = 1;
            }
            if (nl == NULL)
            {
                break;
            }
            src = nl + 1;
        }
        if (!replaced)
        {
            if (pos > 0 && data[pos - 1] != '\n')
            {
                data[pos++] = '\n';
            }
        }
        yia_free(old);
    }
    SDL_memcpy(data + pos, line, SDL_strlen(line));
    pos += SDL_strlen(line);
    data[pos] = '\0';

    SDL_IOStream* io = SDL_IOFromFile(path, "wb");
    if (io == NULL)
    {
        yia_free(data);
        return 0;
    }
    SDL_WriteIO(io, data, pos);
    SDL_CloseIO(io);
    yia_free(data);
    return 1;
}

int app_eq_preset_load(struct app_context* app, const char* name)
{
    if (app == NULL || !eq_preset_name_ok(name))
    {
        return 0;
    }
    char path[YIA_UTILS_MAX_PATH];
    eq_presets_path(app, path, sizeof(path));
    size_t len = 0;
    char* data = eq_presets_read_all(path, &len);
    if (data == NULL)
    {
        return 0;
    }
    size_t name_len = SDL_strlen(name);
    float gain[YIA_EQ_BAND_COUNT] = { 0.0f };
    float preamp = 0.0f;
    int found = 0;
    char* src = data;
    while (src < data + len)
    {
        char* nl = SDL_strchr(src, '\n');
        size_t seg = (nl != NULL) ? (size_t)(nl - src) : (size_t)(data + len - src);
        if (seg > name_len && SDL_strncmp(src, name, name_len) == 0 && src[name_len] == '|')
        {
            const char* p = src + name_len + 1;
            for (int i = 0; i < YIA_EQ_BAND_COUNT; i++)
            {
                gain[i] = (float)SDL_strtod(p, (char**)&p);
                if (*p == '|')
                {
                    p++;
                }
            }
            preamp = (float)SDL_strtod(p, NULL);
            found = 1;
            break;
        }
        if (nl == NULL)
        {
            break;
        }
        src = nl + 1;
    }
    yia_free(data);
    if (!found)
    {
        return 0;
    }

    audio_player_set_eq_gain(app->player, gain, preamp);
    if (app->eq != NULL)
    {
        audio_eq_set_enabled(app->eq, 1);
    }
    plugins_notify(app, YIA_EVENT_EQ_CHANGED, NULL);
    return 1;
}

int app_eq_preset_count(struct app_context* app)
{
    char path[YIA_UTILS_MAX_PATH];
    eq_presets_path(app, path, sizeof(path));
    size_t len = 0;
    char* data = eq_presets_read_all(path, &len);
    if (data == NULL)
    {
        return 0;
    }
    int count = 0;
    char* src = data;
    while (src < data + len)
    {
        char* nl = SDL_strchr(src, '\n');
        size_t seg = (nl != NULL) ? (size_t)(nl - src) : (size_t)(data + len - src);
        if (seg > 0 && src[0] != '\n')
        {
            count++;
        }
        if (nl == NULL)
        {
            break;
        }
        src = nl + 1;
    }
    yia_free(data);
    return count;
}

const char* app_eq_preset_name(struct app_context* app, int index)
{
    char path[YIA_UTILS_MAX_PATH];
    eq_presets_path(app, path, sizeof(path));
    size_t len = 0;
    char* data = eq_presets_read_all(path, &len);
    if (data == NULL || index < 0)
    {
        yia_free(data);
        return NULL;
    }
    static char names[2][48];
    static int slot = 0;
    int current = 0;
    char* src = data;
    while (src < data + len)
    {
        char* nl = SDL_strchr(src, '\n');
        size_t seg = (nl != NULL) ? (size_t)(nl - src) : (size_t)(data + len - src);
        if (seg > 0 && src[0] != '\n')
        {
            char* bar = NULL;
            for (size_t k = 0; k < seg; k++)
            {
                if (src[k] == '|')
                {
                    bar = src + k;
                    break;
                }
            }
            size_t name_len = (bar != NULL) ? (size_t)(bar - src) : seg;
            if (name_len > 0 && name_len < sizeof(names[0]))
            {
                if (current == index)
                {
                    slot = (slot + 1) % 2;
                    SDL_memcpy(names[slot], src, name_len);
                    names[slot][name_len] = '\0';
                    yia_free(data);
                    return names[slot];
                }
                current++;
            }
        }
        if (nl == NULL)
        {
            break;
        }
        src = nl + 1;
    }
    yia_free(data);
    return NULL;
}

/* ---------- 文件对话框 ---------- */

static void SDLCALL file_dialog_callback(void* userdata, const char* const* filelist, int filter)
{
    struct app_context* app = (struct app_context*)userdata;

    (void)filter;
    if (app == NULL || app->pending_mutex == NULL)
    {
        return;
    }
    if (filelist == NULL)
    {
        return;   /* 用户取消（SDL 传入 NULL 或以 NULL 结尾的列表） */
    }

    SDL_LockMutex(app->pending_mutex);
    for (int i = 0; filelist[i] != NULL; i++)
    {
        char* copy = yia_strdup(filelist[i]);
        if (copy != NULL)
        {
            char** grown = (char**)yia_realloc(app->pending_paths,
                                               (size_t)(app->pending_path_count + 1) * sizeof(char*));
            if (grown != NULL)
            {
                app->pending_paths = grown;
                app->pending_paths[app->pending_path_count] = copy;
                app->pending_path_count++;
            }
            else
            {
                yia_free(copy);
            }
        }
    }
    SDL_UnlockMutex(app->pending_mutex);
}

void app_open_file_dialog(struct app_context* app)
{
    if (app == NULL || app->window == NULL)
    {
        return;
    }
    SDL_DialogFileFilter filters[] =
    {
        { ui_text("file_audio"), "mp3;flac;wav;ogg;m4a;aac;opus;wma" },
        { ui_text("file_all"), "*" }
    };
    SDL_ShowOpenFileDialog(file_dialog_callback, app, app->window, filters, 2, NULL, true);
}

void app_open_folder_dialog(struct app_context* app)
{
    if (app == NULL || app->window == NULL)
    {
        return;
    }
    SDL_ShowOpenFolderDialog(file_dialog_callback, app, app->window, NULL, false);
}

static void consume_pending_paths(struct app_context* app)
{
    char** paths = NULL;
    int count = 0;

    SDL_LockMutex(app->pending_mutex);
    if (app->pending_path_count > 0)
    {
        paths = app->pending_paths;
        count = app->pending_path_count;
        app->pending_paths = NULL;
        app->pending_path_count = 0;
    }
    SDL_UnlockMutex(app->pending_mutex);

    if (paths != NULL)
    {
        if (plugins_loaded())
        {
            yia_drop_info drop;
            drop.paths = (const char* const*)paths;
            drop.count = count;
            plugins_notify(app, YIA_EVENT_DROP, &drop);
        }
        app_add_paths(app, (const char* const*)paths, count, 1);
        utils_free_path_list(paths, count);
    }
}

/* ---------- 键盘 ---------- */

int app_handle_key(struct app_context* app, SDL_Keycode key, SDL_Scancode scancode, SDL_Keymod mod)
{
    if (app == NULL)
    {
        return 0;
    }
    int ctrl = (mod & SDL_KMOD_CTRL) != 0;

    /* 文本输入聚焦：可打印键交给 SDL_TEXTINPUT 进输入框，不触发热键/宿主快捷键；
       但 Enter / ↑↓ 要留给插件（搜索/列表选择），未消费时也不落到宿主快捷键。 */
    int text_input_focused = app->text_input_active && app->text_input_buf_ptr != NULL;
    if (text_input_focused &&
        key != SDLK_RETURN && key != SDLK_KP_ENTER &&
        key != SDLK_UP && key != SDLK_DOWN)
    {
        return 0;
    }

    /* 插件优先：返回 1 即拦截，宿主快捷键不再处理 */
    if (plugins_handle_key(app, (int)key, (int)scancode, (int)mod, 0))
    {
        app_notify_activity(app);
        return 1;
    }

    if (text_input_focused)
    {
        return 0;   /* 输入态下未被插件消费的导航/确认键不触发宿主快捷键 */
    }

    /* 插件注册热键（插件 on_key 之后、宿主快捷键之前命中） */
    for (int i = 0; i < app->hotkey_count; i++)
    {
        if (app->hotkeys[i].key == (int)key && app->hotkeys[i].mod == (int)mod)
        {
            plugins_notify(app, YIA_EVENT_HOTKEY, &app->hotkeys[i].cmd_id);
            app_notify_activity(app);
            return 1;
        }
    }

    app_notify_activity(app);

    switch (key)
    {
    case SDLK_SPACE:
        app_toggle_pause(app);
        return 1;

    case SDLK_ESCAPE:
        app->quit = 1;
        return 1;

    case SDLK_RIGHT:
        if (ctrl)
        {
            app_next_track(app, 0);
            app_show_toast(app, ui_text("toast_next"));
        }
        else if (app->current_index >= 0)
        {
            app_seek_to(app, audio_player_get_position(app->player) + 5.0);
            app_show_toast(app, ui_text("toast_fwd"));
        }
        return 1;

    case SDLK_LEFT:
        if (ctrl)
        {
            app_prev_track(app);
            app_show_toast(app, ui_text("toast_prev"));
        }
        else if (app->current_index >= 0)
        {
            app_seek_to(app, audio_player_get_position(app->player) - 5.0);
            app_show_toast(app, ui_text("toast_back"));
        }
        return 1;

    case SDLK_UP:
        app_adjust_volume(app, 0.05f);
        return 1;

    case SDLK_DOWN:
        app_adjust_volume(app, -0.05f);
        return 1;

    case SDLK_M:
        app_toggle_mute(app);
        return 1;

    case SDLK_L:
        app_cycle_loop_mode(app);
        return 1;

    case SDLK_V:
        app_cycle_visual_style(app);
        return 1;

    case SDLK_U:
        app_toggle_desktop_lyrics(app);
        return 1;

    case SDLK_C:
        app_cycle_theme(app);
        return 1;

    case SDLK_F:
        app_open_file_dialog(app);
        return 1;

    case SDLK_O:
        app_open_folder_dialog(app);
        return 1;

    case SDLK_S:
        app_save_playlist(app);
        return 1;

    case SDLK_F11:
        window_frame_toggle_fullscreen(app);
        return 1;

    case SDLK_H:
        app_toggle_favorite(app);
        return 1;

    case SDLK_LEFTBRACKET:
        app_cycle_lyrics_offset(app, -1);
        return 1;

    case SDLK_RIGHTBRACKET:
        app_cycle_lyrics_offset(app, 1);
        return 1;

    case SDLK_A:
        app_toggle_ab(app);
        return 1;

    case SDLK_B:
        app_set_ab_end(app);
        return 1;

    case SDLK_T:
        app_cycle_sleep(app);
        return 1;

    case SDLK_PERIOD:
        app_cycle_speed(app, 1);
        return 1;

    case SDLK_COMMA:
        app_cycle_speed(app, -1);
        return 1;

    default:
        break;
    }

    /* 数字键 1-4 直接切换视觉风格 */
    if (scancode == SDL_SCANCODE_1)
    {
        app->config.visual_style = APP_VISUAL_BARS;
        app_show_toast(app, ui_text("toast_effect"), ui_text("style_bars"));
        return 1;
    }
    if (scancode == SDL_SCANCODE_2)
    {
        app->config.visual_style = APP_VISUAL_COMET;
        app_show_toast(app, ui_text("toast_effect"), ui_text("style_comet"));
        return 1;
    }
    if (scancode == SDL_SCANCODE_3)
    {
        app->config.visual_style = APP_VISUAL_WAVEFORM;
        app_show_toast(app, ui_text("toast_effect"), ui_text("style_waveform"));
        return 1;
    }
    if (scancode == SDL_SCANCODE_4)
    {
        app->config.visual_style = APP_VISUAL_CIRCULAR;
        app_show_toast(app, ui_text("toast_effect"), ui_text("style_circular"));
        return 1;
    }

    return 0;
}

/* ---------- 每帧逻辑 ---------- */

static void update_spectrum(struct app_context* app, double delta_seconds)
{
    /* 从播放器取回回调线程写入的 PCM，喂给 FFT */
    static float tap_buffer[8192 * 2];

    /* 每帧上限：突发大量样本时分摊到多帧处理，避免单帧 CPU 尖峰（余量留在 tap 环里） */
    int frames = audio_player_drain_tap(app->player, tap_buffer, 4096);
    if (frames > 0)
    {
        audio_fft_push_samples(app->fft, tap_buffer, frames);
    }

    enum audio_play_state state = audio_player_get_state(app->player);
    if (state != AUDIO_STATE_PLAYING)
    {
        audio_fft_mark_idle(app->fft, delta_seconds);
    }

    audio_fft_update(app->fft, delta_seconds, app->config.spectrum_attack, app->config.spectrum_release);

    /* v3：每帧把频谱数据推送给插件（零拷贝，仅本次回调有效） */
    if (plugins_loaded())
    {
        plugins_notify_spectrum(app,
                                audio_fft_get_bars(app->fft),
                                audio_fft_get_bar_count(app->fft),
                                audio_fft_get_peaks(app->fft),
                                audio_fft_get_energy(app->fft));
    }
}

static void handle_track_end(struct app_context* app)
{
    if (app->current_index < 0 || app->playlist_count == 0)
    {
        return;
    }
    if (audio_player_get_state(app->player) != AUDIO_STATE_PLAYING)
    {
        return;
    }
    if (!audio_player_is_end_reached(app->player))
    {
        return;
    }

    /* 用户正在拖进度条：只清标志不切歌，等拖完放手后的 seek 重新接管 */
    if (app->progress_dragging)
    {
        audio_player_clear_end(app->player);
        return;
    }

    audio_player_clear_end(app->player);
    if (plugins_loaded())
    {
        notify_track_event(app, YIA_EVENT_TRACK_END);
    }
    app_next_track(app, 1);
}

/* ---------- 临时提示（宿主缓存；渲染由界面插件完成） ---------- */

void app_show_toast(struct app_context* app, const char* fmt, ...)
{
    if (app == NULL || fmt == NULL)
    {
        return;
    }

    va_list args;
    va_start(args, fmt);
    vsnprintf(app->toast_text, sizeof(app->toast_text), fmt, args);
    va_end(args);

    double now = utils_monotonic_seconds();
    app->toast_total = (double)app->config.toast_lifetime_ms / 1000.0;
    app->toast_expire = now + app->toast_total;
}

void app_notify_activity(struct app_context* app)
{
    if (app != NULL)
    {
        app->last_activity = utils_monotonic_seconds();
    }
}

/* ---------- 主循环 ---------- */

void app_run(struct app_context* app)
{
    double last_time = utils_monotonic_seconds();

    media_keys_init();

    while (!app->quit)
    {
        double now = utils_monotonic_seconds();
        double delta = SDL_clamp(now - last_time, 0.0, 0.1);
        last_time = now;
        double frame_start = now;

        /* ---- 事件 ---- */
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            switch (event.type)
            {
            case SDL_EVENT_QUIT:
                app->quit = 1;
                break;

            case SDL_EVENT_KEY_DOWN:
                /* 文本输入模式：退格删字符；Esc 退出输入；Enter/↑↓ 交给插件（搜索选择） */
                if (app->text_input_active)
                {
                    if (event.key.key == SDLK_BACKSPACE && app->text_input_buf_ptr != NULL)
                    {
                        int len = (int)SDL_strlen(app->text_input_buf_ptr);
                        if (len > 0)
                        {
                            len--;
                            while (len > 0 &&
                                   ((unsigned char)app->text_input_buf_ptr[len] & 0xC0) == 0x80)
                            {
                                len--;
                            }
                            app->text_input_buf_ptr[len] = '\0';
                        }
                    }
                    else if (event.key.key == SDLK_ESCAPE)
                    {
                        app->text_input_active = 0;
                        app->text_input_focused_id = -1;
                        app->text_input_buf_ptr = NULL;
                        app->text_input_buf_cap = 0;
                        SDL_StopTextInput(app->window);
                    }
                    else if (event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER ||
                             event.key.key == SDLK_UP || event.key.key == SDLK_DOWN)
                    {
                        app_handle_key(app, event.key.key, event.key.scancode, event.key.mod);
                    }
                    break;
                }
                if (!event.key.repeat || event.key.key == SDLK_RIGHT || event.key.key == SDLK_LEFT ||
                    event.key.key == SDLK_UP || event.key.key == SDLK_DOWN)
                {
                    app_handle_key(app, event.key.key, event.key.scancode, event.key.mod);
                }
                break;

            case SDL_EVENT_MOUSE_MOTION:
                window_frame_handle_motion(app, event.motion.x, event.motion.y);
                app->mouse_x = event.motion.x;
                app->mouse_y = event.motion.y;
                app->mouse_inside = 1;
                app_notify_activity(app);
                break;

            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (event.button.button == SDL_BUTTON_RIGHT)
                {
                    app->mouse_right = 1;
                    app_notify_activity(app);
                    break;
                }
                if (event.button.button == SDL_BUTTON_LEFT)
                {
                    app->mouse_left = 1;
                }
                /* 无边框窗口框架（边缘缩放）优先于 UI */
                if (window_frame_handle_button_down(app, event.button.x, event.button.y))
                {
                    app_notify_activity(app);
                    break;
                }
                /* 双击不再切换全屏；单击/双击都只作为窗口拖动抓手 */
                window_frame_start_drag(app, event.button.x, event.button.y);
                break;

            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (event.button.button == SDL_BUTTON_RIGHT)
                {
                    app->mouse_right = 0;
                }
                if (event.button.button == SDL_BUTTON_LEFT)
                {
                    app->mouse_left = 0;
                }
                window_frame_handle_button_up(app);
                break;

            case SDL_EVENT_DROP_BEGIN:
                app->drop_active = 1;
                app->drop_base_count = app->playlist_count;
                break;

            case SDL_EVENT_DROP_FILE:
                if (utils_path_is_m3u8(event.drop.data))
                {
                    app_add_m3u8(app, event.drop.data);
                }
                else
                {
                    utils_scan_path(event.drop.data, &app->playlist, &app->playlist_count);
                }
                break;

            case SDL_EVENT_DROP_COMPLETE:
                if (app->drop_active)
                {
                    int added = app->playlist_count - app->drop_base_count;
                    app->drop_active = 0;
                    sync_playlist_names(app);
                    if (added > 0)
                    {
                        app_show_toast(app, ui_text("toast_added"), added);
                        if (app->current_index < 0)
                        {
                            app_load_track(app, app->drop_base_count, 1);
                        }
                    }
                    else
                    {
                        app_show_toast(app, ui_text("toast_no_playable_audio"));
                    }
                }
                break;

            case SDL_EVENT_TEXT_INPUT:
                if (app->text_input_active && app->text_input_buf_ptr != NULL &&
                    app->text_input_buf_cap > 1)
                {
                    int cur = (int)SDL_strlen(app->text_input_buf_ptr);
                    int remain = app->text_input_buf_cap - cur - 1;
                    if (remain > 0)
                    {
                        int len = (int)SDL_strlen(event.text.text);
                        if (len > remain)
                        {
                            len = remain;
                        }
                        SDL_memcpy(app->text_input_buf_ptr + cur, event.text.text, (size_t)len);
                        app->text_input_buf_ptr[cur + len] = '\0';
                    }
                }
                break;

            case SDL_EVENT_MOUSE_WHEEL:
                app->mouse_wheel_accum += event.wheel.y;
                app_notify_activity(app);
                break;

            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                app->mouse_inside = 0;
                break;

            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                app->quit = 1;
                break;
            }
}

        /* 全局媒体键：钩子只置位，这里在主循环处理（不在 Windows 消息钩子里切歌） */
        media_keys_set_playing(audio_player_get_state(app->player) == AUDIO_STATE_PLAYING);
        switch (media_keys_poll())
        {
        case MEDIA_KEY_PLAY_PAUSE:
            app_toggle_pause(app);
            break;
        case MEDIA_KEY_NEXT:
            app_next_track(app, 0);
            break;
        case MEDIA_KEY_PREV:
            app_prev_track(app);
            break;
        case MEDIA_KEY_STOP:
            audio_player_pause(app->player);
            app_seek_to(app, 0.0);
            break;
        default:
            break;
        }

        /* 一帧只读一次播放位置（读位置要锁音频流，回调持锁解码时会阻塞主线程） */
        app->cached_position = audio_player_get_position(app->player);

        /* A-B 循环：到达终点后回绕起点（异步 seek，零卡顿） */
        if (app->ab_active && app->ab_end > 0.0 &&
            audio_player_get_state(app->player) == AUDIO_STATE_PLAYING &&
            app->cached_position >= app->ab_end)
        {
            app_seek_to(app, app->ab_start);
        }

        /* 睡眠定时：到点暂停 */
        if (app->sleep_deadline > 0.0 && now >= app->sleep_deadline)
        {
            app->sleep_deadline = 0.0;
            app->sleep_minutes = 0;
            audio_player_pause(app->player);
            app_show_toast(app, ui_text("toast_sleep_done"));
        }

        consume_pending_paths(app);
        cleanup_pending_load(app);

        /* 无缝接歌：解码线程已自动切到下一首（音频零间隙），主线程只补状态 */
        if (audio_player_take_gapless(app->player))
        {
            int next = app->next_preload_index;
            app->next_preload_index = -1;
            if (next >= 0 && next < app->playlist_count && next != app->current_index)
            {
                const struct audio_decoder* decoder = audio_player_get_decoder(app->player);
                if (decoder != NULL)
                {
                    set_track_metadata(app, decoder, app->playlist[next]);
                    if (app->lyrics != NULL)
                    {
                        lyrics_destroy(app->lyrics);
                        app->lyrics = NULL;
                    }
                    app->lyrics = lyrics_load(app->playlist[next]);
                    app->current_index = next;
                    /* 无缝接歌后同步刷新封面（否则右上角残留上一首封面） */
                    refresh_album_art(app, decoder);
                    audio_fft_reset(app->fft);
                    update_window_title(app);
                    if (plugins_loaded())
                    {
                        notify_track_event(app, YIA_EVENT_TRACK_START);
                        notify_state_event(app);
                    }
                }
            }
            maybe_preload_next(app);
        }

        handle_track_end(app);
        update_spectrum(app, delta);

        /* 输入边沿（插件经宿主 API 读取） */
        app->mouse_pressed = app->mouse_left && !app->mouse_left_prev;
        app->mouse_released = !app->mouse_left && app->mouse_left_prev;
        app->mouse_left_prev = app->mouse_left;
        app->mouse_right_pressed = app->mouse_right && !app->mouse_right_prev;
        app->mouse_right_prev = app->mouse_right;

        /* 频谱条数随窗口宽度自适应（固定像素间距，宽屏增多条数而不是拉伸） */
        int window_width = render_gpu_get_width(app->renderer);
        if (window_width > 0)
        {
            int target_bars = SDL_clamp(window_width / 16, 32, 160);
            if (target_bars != audio_fft_get_bar_count(app->fft))
            {
                /* in-place 调整条数：保留滑动窗口与波形，窗口缩放不闪断 */
                if (audio_fft_set_bar_count(app->fft, target_bars) != 0)
                {
                    LOG_ERROR("app: FFT 条数调整失败，保持原样继续");
                }
            }
        }

        /* ---- 渲染 ---- */
        update_background_transition(app, delta);
        apply_pending_album_art(app);
        if (render_gpu_begin_frame(app->renderer, now, audio_fft_get_energy(app->fft)) == 0)
        {
            /* 背景层：clear 后、频谱/UI 前 */
            plugins_background(app, now);
            app->frame_skip_streak = 0;
            plugins_frame(app, now);
        }
        else
        {
            /* 看门狗：连续跳帧说明 swapchain/GPU 挂起（最小化、设备丢失、驱动卡死） */
            app->frame_skip_streak++;
            if (app->frame_skip_streak == 120)
            {
                LOG_ERROR("app: 连续 120 帧渲染跳帧（swapchain/GPU 挂起），请检查显示驱动或窗口状态");
                app->frame_skip_streak = 0;   /* 防刷屏；恢复正常后重新计数 */
            }
        }
        /* 字形上传：各插件 on_draw 中栅格化新字形，必须在本帧渲染通道提交前上传
           （独立命令缓冲先提交，渲染缓冲后提交，同队列顺序执行），
           否则新字形（滚动列表新行 / 新文本）首帧缺失造成文字闪烁 */
        render_text_flush_pending(app->text);
        desktop_lyrics_tick(app->desktop_lyrics, app);
        render_gpu_end_frame(app->renderer);

        /* 看门狗：单帧耗时异常（解码线程持锁/IO 卡/其他阻塞） */
        double frame_elapsed = utils_monotonic_seconds() - frame_start;
        if (frame_elapsed > 1.0)
        {
            LOG_WARN("app: 主循环单帧耗时 %.2fs（>1s，疑似解码/IO 持锁阻塞）", frame_elapsed);
        }
    }

    media_keys_shutdown();
    app_state_save_playback(app);
}

/* ---------- 初始化 ---------- */

int app_initialize(struct app_context* app, int argc, char** argv)
{
    track_meta_init();

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO))
    {
        LOG_ERROR("app: SDL 初始化失败: %s", SDL_GetError());

        return -1;
    }
    /* 无边框窗口靠"任意处按住拖动"交互：聚焦窗口的那次点击必须送达应用 */
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");

    load_config(app);

    /* 无边框窗口：拖拽 / 缩放 / 最大化由 window_frame 模块自实现，
       不进入 Win32 模态移动循环，拖动时渲染不冻结 */
    app->window = SDL_CreateWindow("yiamusic",
                                   app->config.window_width, app->config.window_height,
                                   SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    if (app->window == NULL)
    {
        LOG_ERROR("app: 创建窗口失败: %s", SDL_GetError());

        return -1;
    }

    /* 上次会话的窗口位置（settings/ini 提供；-1 表示交给窗口系统） */
    if (app->config.window_x >= 0 && app->config.window_y >= 0)
    {
        SDL_SetWindowPosition(app->window, app->config.window_x, app->config.window_y);
    }

    window_frame_init(app);

    app->renderer = render_gpu_create(app->window);
    if (app->renderer != NULL)
    {
        apply_theme_background(app);   /* 含星空参数：浅色主题会自动关闭星空 */
        LOG_INFO("app: 星空参数 密度=%.2f 闪烁=%.2f 速度=%.2f 亮度=%.2f 流星=%.2f 星云=%.2f%s",
                 (double)app->config.stars_density,
                 (double)app->config.stars_twinkle,
                 (double)app->config.stars_speed,
                 (double)app->config.stars_brightness,
                 (double)app->config.stars_meteor,
                 (double)app->config.stars_nebula,
                 app->config.stars_enabled ? "" : "（已关闭）");
    }
    if (app->renderer == NULL)
    {
        LOG_ERROR("app: GPU 渲染器初始化失败");

        return -1;
    }

    app->text = render_text_create(render_gpu_get_device(app->renderer), app->config.font_path);

    if (app->config.desktop_lyrics)
    {
        app->desktop_lyrics = desktop_lyrics_create(app->config.font_path);
        if (app->desktop_lyrics != NULL)
        {
            desktop_lyrics_set_visible(app->desktop_lyrics, 1);
        }
    }
    if (app->text != NULL)
    {
        render_gpu_set_text_atlas(app->renderer, render_text_get_atlas(app->text));
    }
    else
    {
        LOG_ERROR("app: 文字渲染初始化失败，界面文字将不可见");

    }

    app->player = audio_player_create();
    if (app->player == NULL)
    {
        LOG_ERROR("app: 音频播放器初始化失败");

        return -1;
    }

    app->fft = audio_fft_create(app->config.fft_size, app->config.spectrum_bar_count);
    if (app->fft == NULL)
    {
        LOG_ERROR("app: FFT 模块初始化失败");

        return -1;
    }

    app->volume = app->config.default_volume;
    audio_player_set_volume(app->player, app->volume);

    /* 均衡器：ini 配置驱动；分配失败保持直通（错误只影响 EQ，不阻断播放） */
    app->eq = audio_eq_create(YIA_AUDIO_SAMPLE_RATE, app->config.eq_gain, app->config.eq_preamp);
    if (app->eq == NULL)
    {
        LOG_ERROR("app: EQ 创建失败，音频保持直通");
    }
    else
    {
        audio_player_set_eq(app->player, app->eq);
        audio_player_set_eq_gain(app->player, app->config.eq_gain, app->config.eq_preamp);
        audio_eq_set_enabled(app->eq, app->config.eq_enabled);
        LOG_INFO("app: 均衡器就绪（enabled=%d）", app->config.eq_enabled);
    }

    app->pending_mutex = SDL_CreateMutex();
    favorites_load(app);

    app_seed_eq_presets();
    plugins_init(app);

    if (collect_initial_tracks(app, argc, argv))
    {
        LOG_INFO("app: 歌曲列表共 %d 首", app->playlist_count);

        app_load_track(app, 0, 1);
    }
    else if (app->playlist_count > 0)
    {
        LOG_INFO("app: 歌曲列表共 %d 首", app->playlist_count);

        if (!app_state_restore_playback(app))
        {
            app_load_track(app, 0, 1);   /* 无历史状态：从头播放 */
        }
    }
    else
    {
        LOG_INFO("app: 未发现音频文件，可按 F 添加音乐或 O 打开文件夹");

    }

    sync_playlist_names(app);
    render_gpu_set_background_enabled(app->renderer, app->config.builtin_background);

    /* 配置已全部加载就绪：广播 CONFIG_RELOAD（插件可在此读取生效配置） */
    plugins_notify(app, YIA_EVENT_CONFIG_RELOAD, NULL);

    SDL_ShowWindow(app->window);
    return 0;
}

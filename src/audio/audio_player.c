#include "audio/audio_player.h"
#include "utils/logger.h"
#include "utils/memory.h"

#include <SDL3/SDL.h>
#include <string.h>
/*
 * 线程模型：
 * - 音频回调线程（实时）：仅从环形队列取数据，绝不解码。
 *   队列空时输出静音；真实 EOF 才标记 end_reached。
 * - 解码线程：后台把解码器输出灌进环形队列（高水位控制），
 *   并异步执行 seek（主线程只提交请求，立即返回）。
 *   两线程通过 data_mutex 保护 decoder / ring / pending_seek / end_of_data。
 * - 主线程：load/unload/seek 设置状态后立即返回，不做同步解码。
 *
 * 好处：音频回调不再被解码阻塞（杜绝underrun抖动），
 *       主线程读播放位置不再被解码卡住（UI 动画稳帧）。
 */

#define YIA_RING_CAPACITY_FRAMES   (1 << 16)   /* 约 1.4 秒缓冲 */
#define YIA_DECODE_CHUNK_FRAMES    4096        /* 解码线程单次解码量 */
#define YIA_TAP_CAPACITY_FRAMES    (1 << 15)
#define YIA_OUTPUT_MAX_FRAMES      8192        /* 回调单次输出上限 */

struct audio_player
{
    SDL_AudioStream* stream;

    /* 解码线程 */
    SDL_Thread* decode_thread;
    SDL_AtomicInt running;

    SDL_Mutex* data_mutex;
    void (*dsp_fn)(void*, float*, int);   /* DSP 槽位（主线程写，解码线程读） */
    void* dsp_userdata;          /* 保护以下全部数据域 */
    struct audio_decoder* decoder;
    float* ring;
    int ring_read;
    int ring_write;
    int ring_count;
    double pending_seek;            /* >=0：待解码线程执行的 seek 目标（秒） */
    int end_of_data;                /* 解码器已到文件末尾 */

    /* 无缝接歌（data_mutex 保护） */
    struct audio_decoder* next_decoder;   /* 预置的下一首；当前曲 EOF 时由解码线程切换 */
    int gapless_switched;                 /* 1 = 解码线程已自动切换（主线程消费后清零） */
    Uint64 gapless_base_frames;           /* 切换瞬间的 frames_played 基线（供位置回绕） */

    /* 当前曲目格式快照（data_mutex 保护；解码线程切歌时刷新，主线程读取） */
    int fmt_bit_rate;
    int fmt_sample_rate;
    int fmt_channels;
    char fmt_codec[16];

    /* 均衡器（data_mutex 保护；指针借用，所有权归 app） */
    struct audio_eq* eq;

    float* scratch;                 /* 解码线程专用 */
    float* output;                  /* 回调线程专用输出缓冲 */

    /* 频谱采样（回调写入，主线程取走） */
    SDL_Mutex* tap_mutex;
    float* tap_ring;
    int tap_head;
    int tap_count;

    Uint64 frames_played;           /* 音频回调累计输出帧数 -> 播放位置（stream 锁保护） */
    float volume;                   /* stream 锁保护 */
    float speed;                    /* 播放速度倍率（stream 锁保护） */
    int state;                      /* enum audio_play_state（stream 锁保护） */
    int end_reached;                /* stream 锁保护 */
};

/* ---------- 环形队列（data_mutex 或单线程内使用） ---------- */

static int ring_pop(float* ring, int capacity, int* read_index, int* count, float* destination, int want_frames)
{
    int taken = 0;

    while (taken < want_frames && *count > 0)
    {
        int contiguous = capacity - *read_index;
        if (contiguous > *count)
        {
            contiguous = *count;
        }
        if (contiguous > want_frames - taken)
        {
            contiguous = want_frames - taken;
        }

        SDL_memcpy(destination + (size_t)taken * YIA_AUDIO_CHANNELS,
                   ring + (size_t)*read_index * YIA_AUDIO_CHANNELS,
                   (size_t)contiguous * YIA_AUDIO_BYTES_PER_FRAME);
        *read_index = (*read_index + contiguous) % capacity;
        *count -= contiguous;
        taken += contiguous;
    }
    return taken;
}

static void ring_push(float* ring, int capacity, int* write_index, int* count, const float* source, int frames)
{
    int written = 0;

    while (written < frames)
    {
        int contiguous = capacity - *write_index;
        if (contiguous > frames - written)
        {
            contiguous = frames - written;
        }

        SDL_memcpy(ring + (size_t)*write_index * YIA_AUDIO_CHANNELS,
                   source + (size_t)written * YIA_AUDIO_CHANNELS,
                   (size_t)contiguous * YIA_AUDIO_BYTES_PER_FRAME);
        *write_index = (*write_index + contiguous) % capacity;
        written += contiguous;
        *count += contiguous;
    }
}

/* ---------- 解码线程 ---------- */

static void refresh_format_locked(struct audio_player* player);   /* 前向声明（定义在后） */

static void apply_seek_locked(struct audio_player* player, double seconds)
{
    if (audio_decoder_seek(player->decoder, seconds) == 0)
    {
        player->ring_read = 0;
        player->ring_write = 0;
        player->ring_count = 0;
        player->end_of_data = 0;
        if (player->eq != NULL)
        {
            audio_eq_reset(player->eq);   /* seek 后清滤波器延迟线，避免瞬态 */
        }
    }
    player->pending_seek = -1.0;
}

static int SDLCALL decode_thread_func(void* data)
{
    struct audio_player* player = (struct audio_player*)data;

    while (SDL_GetAtomicInt(&player->running))
    {
        int did_work = 0;

        SDL_LockMutex(player->data_mutex);
        {
            if (player->decoder != NULL)
            {
                /* 异步 seek */
                if (player->pending_seek >= 0.0)
                {
                    apply_seek_locked(player, player->pending_seek);
                    did_work = 1;
                }

                /* 高水位 refill：队列快满时暂停解码 */
                if (player->pending_seek < 0.0 && !player->end_of_data &&
                    player->ring_count <= YIA_RING_CAPACITY_FRAMES - YIA_DECODE_CHUNK_FRAMES)
                {
                    int decoded = audio_decoder_read(player->decoder, player->scratch, YIA_DECODE_CHUNK_FRAMES);
                    if (decoded > 0)
                    {
                        /* 均衡器就地处理（在写环之前，回调侧无感知） */
                        if (player->eq != NULL)
                        {
                            audio_eq_process(player->eq, player->scratch, decoded);
                        }
                        /* DSP 插件处理（EQ 后；实时约束：插件须纯数学，禁止阻塞/分配） */
                        if (player->dsp_fn != NULL)
                        {
                            player->dsp_fn(player->dsp_userdata, player->scratch, decoded);
                        }
                        ring_push(player->ring, YIA_RING_CAPACITY_FRAMES,
                                  &player->ring_write, &player->ring_count,
                                  player->scratch, decoded);
                        did_work = 1;
                    }
                    else
                    {
                        /* 当前曲 EOF：优先无缝切换到已预置的下一首。
                           ring 保留上一曲尾部未播 PCM，新解码器从其后继续填，
                           回调侧无感知，音频输出零间隙。 */
                        if (player->next_decoder != NULL)
                        {
                            audio_decoder_close(&player->decoder);
                            player->decoder = player->next_decoder;
                            player->next_decoder = NULL;
                            player->end_of_data = 0;
                            refresh_format_locked(player);
                            if (player->eq != NULL)
                            {
                                audio_eq_reset(player->eq);   /* 新曲开播：清滤波器延迟线 */
                            }
                            /* 近似读 frames_played（回调线程写，偏差 ≤ 一次回调量）：
                               take_gapless 据此把播放计数回绕到新曲的 0 位置 */
                            player->gapless_base_frames = player->frames_played;
                            player->gapless_switched = 1;
                            did_work = 1;
                        }
                        else
                        {
                            player->end_of_data = 1;
                        }
                    }
                }
            }
        }
        SDL_UnlockMutex(player->data_mutex);

        if (!did_work)
        {
            SDL_Delay(2);   /* 队列充足 / 空闲：2ms 轮询（CPU 占用可忽略） */
        }
    }
    return 0;
}

/* ---------- 音频回调（只取数据，不解码） ---------- */

static void SDLCALL audio_stream_callback(void* userdata, SDL_AudioStream* stream, int additional_amount, int total_amount)
{
    struct audio_player* player = (struct audio_player*)userdata;

    (void)total_amount;

    if (player == NULL || additional_amount <= 0)
    {
        return;
    }

    int want_frames = SDL_min(additional_amount / YIA_AUDIO_BYTES_PER_FRAME, YIA_OUTPUT_MAX_FRAMES);
    if (want_frames <= 0)
    {
        return;
    }

    float* output = player->output;
    int delivered = 0;
    int tap_this_call = 0;

    SDL_LockMutex(player->data_mutex);
    {
        if (player->pending_seek >= 0.0)
        {
            /* seek 尚未生效（priming）：输出静音，不标 EOF，不采频谱 */
            SDL_memset(output, 0, (size_t)want_frames * YIA_AUDIO_BYTES_PER_FRAME);
            delivered = want_frames;
        }
        else
        {
            delivered = ring_pop(player->ring, YIA_RING_CAPACITY_FRAMES,
                                 &player->ring_read, &player->ring_count,
                                 output, want_frames);
            if (delivered > 0)
            {
                tap_this_call = 1;
            }
            if (delivered < want_frames)
            {
                /* 瞬时 underrun 或真实 EOF */
                SDL_memset(output + (size_t)delivered * YIA_AUDIO_CHANNELS, 0,
                           (size_t)(want_frames - delivered) * YIA_AUDIO_BYTES_PER_FRAME);
                if (delivered == 0 && player->end_of_data && player->decoder != NULL)
                {
                    player->end_reached = 1;
                }
                delivered = want_frames;
            }
        }
    }
    SDL_UnlockMutex(player->data_mutex);

    /* 频谱采样：写入原始（音量前）PCM */
    if (tap_this_call && player->tap_mutex != NULL)
    {
        SDL_LockMutex(player->tap_mutex);
        {
            int free_frames = YIA_TAP_CAPACITY_FRAMES - player->tap_count;
            if (free_frames > 0)
            {
                int copy_frames = SDL_min(delivered, free_frames);
                int source_start = delivered - copy_frames;
                ring_push(player->tap_ring, YIA_TAP_CAPACITY_FRAMES,
                          &player->tap_head, &player->tap_count,
                          output + (size_t)source_start * YIA_AUDIO_CHANNELS,
                          copy_frames);
            }
        }
        SDL_UnlockMutex(player->tap_mutex);
    }

    /* 音量 */
    if (player->volume < 0.999f)
    {
        int total_samples = delivered * YIA_AUDIO_CHANNELS;
        for (int i = 0; i < total_samples; i++)
        {
            output[i] *= player->volume;
        }
    }

    SDL_PutAudioStreamData(stream, output, delivered * YIA_AUDIO_BYTES_PER_FRAME);

    /* 回调本身运行在 stream 锁内（SDL3 保证），直接更新播放计数；
       主线程读位置时锁 stream，天然互斥 */
    player->frames_played += (Uint64)delivered;
}

/* ---------- 生命周期 ---------- */

struct audio_player* audio_player_create(void)
{
    struct audio_player* player = (struct audio_player*)yia_calloc(1, sizeof(struct audio_player));
    if (player == NULL)
    {
        return NULL;
    }

    player->volume = 1.0f;
    player->speed = 1.0f;
    player->state = AUDIO_STATE_STOPPED;
    SDL_SetAtomicInt(&player->running, 0);

    SDL_AudioSpec desired;
    SDL_zero(desired);
    desired.format = SDL_AUDIO_F32;
    desired.channels = YIA_AUDIO_CHANNELS;
    desired.freq = YIA_AUDIO_SAMPLE_RATE;

    player->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &desired,
                                               audio_stream_callback, player);
    if (player->stream == NULL)
    {
        LOG_ERROR("player: 打开音频设备失败: %s", SDL_GetError());

        yia_free(player);
        return NULL;
    }

    player->data_mutex = SDL_CreateMutex();
    player->tap_mutex = SDL_CreateMutex();
    player->ring = (float*)yia_calloc((size_t)YIA_RING_CAPACITY_FRAMES * YIA_AUDIO_CHANNELS, sizeof(float));
    player->tap_ring = (float*)yia_calloc((size_t)YIA_TAP_CAPACITY_FRAMES * YIA_AUDIO_CHANNELS, sizeof(float));
    player->scratch = (float*)yia_calloc((size_t)YIA_DECODE_CHUNK_FRAMES * YIA_AUDIO_CHANNELS, sizeof(float));
    player->output = (float*)yia_calloc((size_t)YIA_OUTPUT_MAX_FRAMES * YIA_AUDIO_CHANNELS, sizeof(float));

    if (player->data_mutex == NULL || player->tap_mutex == NULL ||
        player->ring == NULL || player->tap_ring == NULL ||
        player->scratch == NULL || player->output == NULL)
    {
        LOG_ERROR("player: 分配音频缓冲失败");

        audio_player_destroy(player);
        return NULL;
    }

    SDL_SetAtomicInt(&player->running, 1);
    player->decode_thread = SDL_CreateThread(decode_thread_func, "yia-decode", player);
    if (player->decode_thread == NULL)
    {
        LOG_ERROR("player: 创建解码线程失败: %s", SDL_GetError());

        SDL_SetAtomicInt(&player->running, 0);
        audio_player_destroy(player);
        return NULL;
    }

    return player;
}

/* 内部卸载：要求调用方已持有 stream 锁 */
static void unload_locked(struct audio_player* player)
{
    SDL_PauseAudioStreamDevice(player->stream);
    SDL_ClearAudioStream(player->stream);

    SDL_LockMutex(player->data_mutex);
    {
        if (player->decoder != NULL)
        {
            audio_decoder_close(&player->decoder);
        }
        if (player->next_decoder != NULL)
        {
            audio_decoder_close(&player->next_decoder);
            player->next_decoder = NULL;
        }
        player->pending_seek = -1.0;
        player->ring_read = 0;
        player->ring_write = 0;
        player->ring_count = 0;
        player->end_of_data = 0;
        player->gapless_switched = 0;
        if (player->eq != NULL)
        {
            audio_eq_reset(player->eq);   /* 卸载（含手动切歌/销毁）后清滤波器延迟线 */
        }
        player->gapless_base_frames = 0;
        player->frames_played = 0;
        player->end_reached = 0;
        player->state = AUDIO_STATE_STOPPED;
    }
    SDL_UnlockMutex(player->data_mutex);
}

void audio_player_destroy(struct audio_player* player)
{
    if (player == NULL)
    {
        return;
    }

    if (player->decode_thread != NULL)
    {
        SDL_SetAtomicInt(&player->running, 0);
        SDL_WaitThread(player->decode_thread, NULL);
        player->decode_thread = NULL;
    }

    audio_player_unload(player);

    if (player->stream != NULL)
    {
        SDL_DestroyAudioStream(player->stream);
    }
    if (player->data_mutex != NULL)
    {
        SDL_DestroyMutex(player->data_mutex);
    }
    if (player->tap_mutex != NULL)
    {
        SDL_DestroyMutex(player->tap_mutex);
    }
    yia_free(player->ring);
    yia_free(player->tap_ring);
    yia_free(player->scratch);
    yia_free(player->output);
    yia_free(player);
}

/* 刷新格式快照（调用方必须已持有 data_mutex） */
static void refresh_format_locked(struct audio_player* player)
{
    player->fmt_bit_rate = 0;
    player->fmt_sample_rate = 0;
    player->fmt_channels = 0;
    SDL_strlcpy(player->fmt_codec, "?", sizeof(player->fmt_codec));
    if (player->decoder != NULL)
    {
        int bit_rate = 0, sample_rate = 0, channels = 0;
        const char* codec = "?";
        if (audio_decoder_get_format(player->decoder, &bit_rate, &sample_rate,
                                     &channels, &codec))
        {
            player->fmt_bit_rate = bit_rate;
            player->fmt_sample_rate = sample_rate;
            player->fmt_channels = channels;
            SDL_strlcpy(player->fmt_codec, codec != NULL ? codec : "?",
                        sizeof(player->fmt_codec));
        }
    }
}

int audio_player_get_format(struct audio_player* player,
                            int* out_bit_rate, int* out_sample_rate,
                            int* out_channels, const char** out_codec)
{
    if (player == NULL)
    {
        return 0;
    }
    SDL_LockMutex(player->data_mutex);
    int ok = (player->decoder != NULL) ? 1 : 0;
    if (out_bit_rate != NULL) *out_bit_rate = player->fmt_bit_rate;
    if (out_sample_rate != NULL) *out_sample_rate = player->fmt_sample_rate;
    if (out_channels != NULL) *out_channels = player->fmt_channels;
    if (out_codec != NULL) *out_codec = player->fmt_codec;
    SDL_UnlockMutex(player->data_mutex);
    return ok;
}

int audio_player_load(struct audio_player* player, struct audio_decoder* decoder)
{
    if (player == NULL || decoder == NULL)
    {
        return -1;
    }

    SDL_LockAudioStream(player->stream);
    {
        unload_locked(player);

        SDL_LockMutex(player->data_mutex);
        {
            player->decoder = decoder;
            player->ring_read = 0;
            player->ring_write = 0;
            player->ring_count = 0;
            player->end_of_data = 0;
            player->pending_seek = -1.0;
            player->frames_played = 0;
            player->end_reached = 0;
            player->state = AUDIO_STATE_PLAYING;
            refresh_format_locked(player);
        }
        SDL_UnlockMutex(player->data_mutex);

        SDL_ClearAudioStream(player->stream);
        SDL_ResumeAudioStreamDevice(player->stream);
    }
    SDL_UnlockAudioStream(player->stream);

    /* 队列由解码线程异步填充，无需同步预填充 */
    return 0;
}

void audio_player_set_next(struct audio_player* player, struct audio_decoder* decoder)
{
    if (player == NULL)
    {
        return;
    }
    SDL_LockMutex(player->data_mutex);
    {
        if (player->next_decoder != NULL)
        {
            audio_decoder_close(&player->next_decoder);   /* 替换旧预置：旧者从未播放，直接释放 */
        }
        player->next_decoder = decoder;
    }
    SDL_UnlockMutex(player->data_mutex);
}

int audio_player_take_gapless(struct audio_player* player)
{
    int switched = 0;
    if (player == NULL)
    {
        return 0;
    }
    /* 锁序 stream -> data（与 load / 音频回调一致）：
       播放计数回绕必须在 stream 锁内与回调线程互斥 */
    SDL_LockAudioStream(player->stream);
    {
        SDL_LockMutex(player->data_mutex);
        if (player->gapless_switched)
        {
            player->gapless_switched = 0;
            if (player->gapless_base_frames <= player->frames_played)
            {
                player->frames_played -= player->gapless_base_frames;   /* 位置回绕到新曲 0 秒 */
            }
            else
            {
                player->frames_played = 0;
            }
            player->gapless_base_frames = 0;
            switched = 1;
        }
        SDL_UnlockMutex(player->data_mutex);
    }
    SDL_UnlockAudioStream(player->stream);
    return switched;
}

struct audio_decoder* audio_player_consume_next(struct audio_player* player)
{
    if (player == NULL)
    {
        return NULL;
    }
    SDL_LockMutex(player->data_mutex);
    struct audio_decoder* decoder = player->next_decoder;
    player->next_decoder = NULL;
    SDL_UnlockMutex(player->data_mutex);
    return decoder;
}

const struct audio_decoder* audio_player_get_decoder(struct audio_player* player)
{
    if (player == NULL)
    {
        return NULL;
    }
    SDL_LockMutex(player->data_mutex);
    const struct audio_decoder* decoder = player->decoder;
    SDL_UnlockMutex(player->data_mutex);
    return decoder;
}

void audio_player_set_eq(struct audio_player* player, struct audio_eq* eq)
{
    if (player == NULL)
    {
        return;
    }
    SDL_LockMutex(player->data_mutex);
    player->eq = eq;   /* 指针借用：所有权归调用方，此处不销毁 */
    SDL_UnlockMutex(player->data_mutex);
}

void audio_player_set_eq_gain(struct audio_player* player, const float gain_db[10], float preamp_db)
{
    if (player == NULL)
    {
        return;
    }
    SDL_LockMutex(player->data_mutex);
    if (player->eq != NULL)
    {
        audio_eq_set_gain(player->eq, gain_db, preamp_db);
    }
    SDL_UnlockMutex(player->data_mutex);
}

void audio_player_get_eq_gain(struct audio_player* player, float out_gain[10], float* out_preamp)
{
    if (player == NULL || out_gain == NULL)
    {
        if (out_preamp != NULL)
        {
            *out_preamp = 0.0f;
        }
        return;
    }
    SDL_LockMutex(player->data_mutex);
    if (player->eq != NULL)
    {
        audio_eq_get_gain(player->eq, out_gain, out_preamp);
    }
    else
    {
        for (int i = 0; i < 10; i++)
        {
            out_gain[i] = 0.0f;
        }
        if (out_preamp != NULL)
        {
            *out_preamp = 0.0f;
        }
    }
    SDL_UnlockMutex(player->data_mutex);
}

void audio_player_unload(struct audio_player* player)
{
    if (player == NULL)
    {
        return;
    }

    SDL_LockAudioStream(player->stream);
    {
        unload_locked(player);
    }
    SDL_UnlockAudioStream(player->stream);

    if (player->tap_mutex != NULL)
    {
        SDL_LockMutex(player->tap_mutex);
        player->tap_count = 0;
        SDL_UnlockMutex(player->tap_mutex);
    }
}

void audio_player_play(struct audio_player* player)
{
    if (player == NULL || player->state == AUDIO_STATE_PLAYING)
    {
        return;
    }
    SDL_LockAudioStream(player->stream);
    {
        SDL_LockMutex(player->data_mutex);
        if (player->decoder != NULL)
        {
            SDL_ResumeAudioStreamDevice(player->stream);
            player->state = AUDIO_STATE_PLAYING;
        }
        SDL_UnlockMutex(player->data_mutex);
    }
    SDL_UnlockAudioStream(player->stream);
}

void audio_player_pause(struct audio_player* player)
{
    if (player == NULL || player->state != AUDIO_STATE_PLAYING)
    {
        return;
    }
    SDL_LockAudioStream(player->stream);
    {
        SDL_PauseAudioStreamDevice(player->stream);
        player->state = AUDIO_STATE_PAUSED;
    }
    SDL_UnlockAudioStream(player->stream);
}

void audio_player_stop(struct audio_player* player)
{
    if (player == NULL)
    {
        return;
    }
    audio_player_unload(player);
}

void audio_player_set_speed(struct audio_player* player, float speed)
{
    if (player == NULL)
    {
        return;
    }
    float clamped = SDL_clamp(speed, 0.5f, 2.0f);
    SDL_LockAudioStream(player->stream);
    player->speed = clamped;
    SDL_SetAudioStreamFrequencyRatio(player->stream, clamped);
    SDL_UnlockAudioStream(player->stream);
}

float audio_player_get_speed(struct audio_player* player)
{
    if (player == NULL)
    {
        return 1.0f;
    }
    SDL_LockAudioStream(player->stream);
    float speed = player->speed;
    SDL_UnlockAudioStream(player->stream);
    return speed;
}

void audio_player_set_dsp(struct audio_player* player, void (*fn)(void*, float*, int), void* userdata)
{
    if (player == NULL)
    {
        return;
    }
    SDL_LockMutex(player->data_mutex);
    player->dsp_fn = fn;
    player->dsp_userdata = userdata;
    SDL_UnlockMutex(player->data_mutex);
}

void audio_player_set_volume(struct audio_player* player, float volume)
{
    if (player == NULL)
    {
        return;
    }
    SDL_LockAudioStream(player->stream);
    player->volume = SDL_clamp(volume, 0.0f, 1.0f);
    SDL_UnlockAudioStream(player->stream);
}

float audio_player_get_volume(struct audio_player* player)
{
    if (player == NULL)
    {
        return 0.0f;
    }
    SDL_LockAudioStream(player->stream);
    float volume = player->volume;
    SDL_UnlockAudioStream(player->stream);
    return volume;
}

int audio_player_seek(struct audio_player* player, double seconds)
{
    if (player == NULL)
    {
        return -1;
    }

    /* 时长钳制 + 提交 seek 在同一把锁内完成：解码线程可能正无缝切换
       （锁内 close 旧 decoder），锁外读 duration 会造成 use-after-free。
       解码线程长时间持锁时最多等 ~250ms，拿不到锁放弃本次 seek 不阻塞。 */
    for (int i = 0; i < 250; i++)
    {
        if (SDL_TryLockMutex(player->data_mutex))
        {
            if (player->decoder == NULL)
            {
                SDL_UnlockMutex(player->data_mutex);
                return -1;
            }
            double duration = audio_decoder_get_duration(player->decoder);
            if (duration > 0.0)
            {
                seconds = SDL_clamp(seconds, 0.0, duration);
            }
            player->pending_seek = seconds;
            player->ring_read = 0;
            player->ring_write = 0;
            player->ring_count = 0;
            player->end_of_data = 0;
            SDL_UnlockMutex(player->data_mutex);

            SDL_LockAudioStream(player->stream);
            {
                player->frames_played = (Uint64)(seconds * (double)YIA_AUDIO_SAMPLE_RATE + 0.5);
                player->end_reached = 0;
                SDL_ClearAudioStream(player->stream);
            }
            SDL_UnlockAudioStream(player->stream);
            return 0;
        }
        SDL_Delay(1);
    }
    return -1;   /* 解码线程长时间持锁：放弃本次 seek，绝不阻塞主线程 */
}

double audio_player_get_position(struct audio_player* player)
{
    if (player == NULL)
    {
        return 0.0;
    }
    SDL_LockAudioStream(player->stream);
    double position = (double)player->frames_played / (double)YIA_AUDIO_SAMPLE_RATE;
    SDL_UnlockAudioStream(player->stream);
    return position;
}

double audio_player_get_duration(struct audio_player* player)
{
    if (player == NULL)
    {
        return 0.0;
    }
    /* 带超时的锁：解码线程在锁内做 IO/解码/seek，IO 挂起时若直接等锁
       会无限阻塞主线程（画面冻结）。最多等 ~250ms 后返回 0。 */
    for (int i = 0; i < 250; i++)
    {
        if (SDL_TryLockMutex(player->data_mutex))   /* SDL3: bool，true=拿到锁 */
        {
            double duration = audio_decoder_get_duration(player->decoder);
            SDL_UnlockMutex(player->data_mutex);
            return duration;
        }
        SDL_Delay(1);
    }
    return 0.0;   /* 解码线程长时间持锁：返回 0，绝不阻塞调用方 */
}

enum audio_play_state audio_player_get_state(struct audio_player* player)
{
    if (player == NULL)
    {
        return AUDIO_STATE_STOPPED;
    }
    SDL_LockAudioStream(player->stream);
    enum audio_play_state state = (enum audio_play_state)player->state;
    SDL_UnlockAudioStream(player->stream);
    return state;
}

int audio_player_drain_tap(struct audio_player* player, float* buffer, int max_frames)
{
    if (player == NULL || buffer == NULL || max_frames <= 0)
    {
        return 0;
    }

    int taken = 0;
    SDL_LockMutex(player->tap_mutex);
    {
        int read_index = (player->tap_head - player->tap_count + YIA_TAP_CAPACITY_FRAMES) % YIA_TAP_CAPACITY_FRAMES;
        taken = ring_pop(player->tap_ring, YIA_TAP_CAPACITY_FRAMES, &read_index, &player->tap_count,
                         buffer, max_frames);
    }
    SDL_UnlockMutex(player->tap_mutex);
    return taken;
}

int audio_player_is_end_reached(struct audio_player* player)
{
    if (player == NULL)
    {
        return 0;
    }
    SDL_LockAudioStream(player->stream);
    int end = player->end_reached;
    SDL_UnlockAudioStream(player->stream);
    return end;
}

void audio_player_clear_end(struct audio_player* player)
{
    if (player == NULL)
    {
        return;
    }
    SDL_LockAudioStream(player->stream);
    player->end_reached = 0;
    SDL_UnlockAudioStream(player->stream);
}

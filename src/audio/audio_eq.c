#include "audio/audio_eq.h"
#include "utils/logger.h"
#include "utils/memory.h"

#include <SDL3/SDL.h>
#include <math.h>

#define YIA_PI 3.14159265358979323846

/* 每段 peaking 滤波器的双通道状态（交织立体声：L/R 各一套） */
struct eq_band_s
{
    float b0, b1, b2;
    float a1, a2;

    float x1l, x2l, y1l, y2l;   /* 左声道延迟线 */
    float x1r, x2r, y1r, y2r;   /* 右声道延迟线 */

    int active;                 /* 0 = 直通段（增益 ≈ 0），跳过以省算力 */
};

struct audio_eq_s
{
    int sample_rate;
    float preamp;
    float preamp_db;
    float gain_db[YIA_EQ_BAND_COUNT];
    struct eq_band_s bands[YIA_EQ_BAND_COUNT];
    SDL_AtomicInt enabled;
};

/* 标准 10 段中心频率 */
static const float band_freqs[YIA_EQ_BAND_COUNT] =
{
    31.25f, 62.5f, 125.0f, 250.0f, 500.0f,
    1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f
};

/* 重算全部系数与增益（create / set_gain 共用；调用方保证与 process 互斥） */
static void eq_recompute(struct audio_eq_s* eq, int sample_rate,
                         const float gain_db[YIA_EQ_BAND_COUNT], float preamp_db)
{
    eq->sample_rate = sample_rate;
    eq->preamp_db = SDL_clamp(preamp_db, -12.0f, 12.0f);
    eq->preamp = powf(10.0f, eq->preamp_db / 20.0f);

    const float q = 1.0f;
    for (int i = 0; i < YIA_EQ_BAND_COUNT; i++)
    {
        struct eq_band_s* band = &eq->bands[i];
        float gain = gain_db != NULL ? SDL_clamp(gain_db[i], -12.0f, 12.0f) : 0.0f;
        eq->gain_db[i] = gain;

        /* |gain| < 0.01 dB 视为直通段：不计算系数，process 直接跳过 */
        if (SDL_fabsf(gain) < 0.01f)
        {
            band->active = 0;
            continue;
        }

        float a = powf(10.0f, gain / 40.0f);       /* 振幅比 A = 10^(dB/40) */
        float w0 = 2.0f * (float)YIA_PI * band_freqs[i] / (float)sample_rate;
        float alpha = sinf(w0) / (2.0f * q);

        float cos_w0 = cosf(w0);
        float b0 = 1.0f + alpha * a;
        float b1 = -2.0f * cos_w0;
        float b2 = 1.0f - alpha * a;
        float a0 = 1.0f + alpha / a;
        float a1 = -2.0f * cos_w0;
        float a2 = 1.0f - alpha / a;

        band->b0 = b0 / a0;
        band->b1 = b1 / a0;
        band->b2 = b2 / a0;
        band->a1 = a1 / a0;
        band->a2 = a2 / a0;
        band->active = 1;
    }
}

struct audio_eq_s* audio_eq_create(int sample_rate, const float gain_db[YIA_EQ_BAND_COUNT], float preamp_db)
{
    struct audio_eq_s* eq = (struct audio_eq_s*)yia_calloc(1, sizeof(struct audio_eq_s));
    if (eq == NULL)
    {
        return NULL;
    }

    eq_recompute(eq, sample_rate, gain_db, preamp_db);
    SDL_SetAtomicInt(&eq->enabled, 0);
    return eq;
}

void audio_eq_destroy(struct audio_eq_s* eq)
{
    yia_free(eq);
}

void audio_eq_process(struct audio_eq_s* eq, float* frames, int frame_count)
{
    if (eq == NULL || frames == NULL || frame_count <= 0)
    {
        return;
    }
    if (!SDL_GetAtomicInt(&eq->enabled))
    {
        return;
    }

    const float pre = eq->preamp;
    for (int i = 0; i < frame_count; i++)
    {
        float l = frames[i * 2] * pre;
        float r = frames[i * 2 + 1] * pre;

        for (int b = 0; b < YIA_EQ_BAND_COUNT; b++)
        {
            struct eq_band_s* band = &eq->bands[b];
            if (!band->active)
            {
                continue;
            }

            /* 左声道：y = b0*x + b1*x1 + b2*x2 - a1*y1 - a2*y2 */
            float yl = band->b0 * l + band->b1 * band->x1l + band->b2 * band->x2l -
                       band->a1 * band->y1l - band->a2 * band->y2l;
            band->x2l = band->x1l;
            band->x1l = l;
            band->y2l = band->y1l;
            band->y1l = yl;
            l = yl;

            /* 右声道 */
            float yr = band->b0 * r + band->b1 * band->x1r + band->b2 * band->x2r -
                       band->a1 * band->y1r - band->a2 * band->y2r;
            band->x2r = band->x1r;
            band->x1r = r;
            band->y2r = band->y1r;
            band->y1r = yr;
            r = yr;
        }

        frames[i * 2] = l;
        frames[i * 2 + 1] = r;
    }
}

void audio_eq_reset(struct audio_eq_s* eq)
{
    if (eq == NULL)
    {
        return;
    }
    for (int i = 0; i < YIA_EQ_BAND_COUNT; i++)
    {
        struct eq_band_s* band = &eq->bands[i];
        band->x1l = band->x2l = band->y1l = band->y2l = 0.0f;
        band->x1r = band->x2r = band->y1r = band->y2r = 0.0f;
    }
}

void audio_eq_set_enabled(struct audio_eq_s* eq, int enabled)
{
    if (eq != NULL)
    {
        SDL_SetAtomicInt(&eq->enabled, enabled ? 1 : 0);
    }
}

void audio_eq_set_gain(struct audio_eq_s* eq, const float gain_db[YIA_EQ_BAND_COUNT], float preamp_db)
{
    if (eq == NULL)
    {
        return;
    }
    eq_recompute(eq, eq->sample_rate, gain_db, preamp_db);
    audio_eq_reset(eq);   /* 系数突变后清延迟线，避免瞬态/爆音 */
}

void audio_eq_get_gain(const struct audio_eq_s* eq, float out_gain[YIA_EQ_BAND_COUNT], float* out_preamp)
{
    if (eq == NULL || out_gain == NULL)
    {
        if (out_preamp != NULL)
        {
            *out_preamp = 0.0f;
        }
        return;
    }
    for (int i = 0; i < YIA_EQ_BAND_COUNT; i++)
    {
        out_gain[i] = eq->gain_db[i];
    }
    if (out_preamp != NULL)
    {
        *out_preamp = eq->preamp_db;
    }
}

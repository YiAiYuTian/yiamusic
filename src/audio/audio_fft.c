#include "audio/audio_fft.h"
#include "utils/std.h"
#include "utils/memory.h"

#include <math.h>

/*
 * 内部结构：
 * - 采样窗口： Hann 加窗 + 基-2 迭代 FFT
 * - 频段映射： 按对数频率刻度把 FFT bin 归并为 bar_count 条
 * - 动态处理： attack 上升平滑 / release 指数衰减 / 峰值保持下落
 */

struct audio_fft_s
{
    int fft_size;
    int half_size;
    int bar_count;

    /* 滑动窗口（单声道混合后） */
    float* window_samples;
    int window_fill;

    /* 时域波形环（单声道，供波形模式绘制） */
    float* waveform;
    int waveform_head;
    int waveform_count;

    /* FFT 工作区 */
    float* fft_real;
    float* fft_imag;
    float* hann_window;
    int* bit_reverse;
    float* twiddle_real;        /* 预计算旋转因子 exp(-2πi·k/N)，k in [0, N/2) */
    float* twiddle_imag;

    /* 每 bin 的幅值 0..1（去直流、归一化后） */
    float* bin_magnitude;

    /* 每条频谱条的 bin 归并范围 */
    int* bar_start_bin;
    int* bar_end_bin;

    /* raw_values: 本次分析的瞬时值；bars: 平滑/衰减后的输出值 */
    float* raw_values;
    float* bars;
    float* peak;
    float* peak_velocity;
    float energy;

    float sensitivity;
};

/* 就地迭代基-2 FFT（DIT，位反转置换 + 蝶形，旋转因子查表） */
static void fft_radix2_inplace(float* real, float* imag, int size,
                               const int* bit_reverse,
                               const float* twiddle_real, const float* twiddle_imag)
{
    for (int i = 0; i < size; i++)
    {
        int j = bit_reverse[i];
        if (j > i)
        {
            float temp_real = real[i];
            float temp_imag = imag[i];
            real[i] = real[j];
            imag[i] = imag[j];
            real[j] = temp_real;
            imag[j] = temp_imag;
        }
    }

    for (int stage_size = 2; stage_size <= size; stage_size <<= 1)
    {
        int half_stage = stage_size >> 1;
        int twiddle_stride = size / stage_size;   /* W^offset -> 表项 offset * stride */

        for (int group = 0; group < size; group += stage_size)
        {
            for (int offset = 0; offset < half_stage; offset++)
            {
                int table_index = offset * twiddle_stride;
                float tw_re = twiddle_real[table_index];
                float tw_im = twiddle_imag[table_index];

                int even_index = group + offset;
                int odd_index = even_index + half_stage;

                float odd_real = real[odd_index] * tw_re - imag[odd_index] * tw_im;
                float odd_imag = real[odd_index] * tw_im + imag[odd_index] * tw_re;

                real[odd_index] = real[even_index] - odd_real;
                imag[odd_index] = imag[even_index] - odd_imag;
                real[even_index] += odd_real;
                imag[even_index] += odd_imag;
            }
        }
    }
}

/* 对数频段映射：把 FFT bin 按对数频率归并为 bar_count 条。
   create 与 audio_fft_set_bar_count 共用；运行期调整条数时只重算这里，
   滑动窗口与波形数据保持不动（窗口缩放不闪断）。 */
static void rebuild_bar_mapping(struct audio_fft_s* analyzer)
{
    const float min_bin = 1.0f;
    const float max_bin = (float)analyzer->half_size - 1.0f;
    const int bar_count = analyzer->bar_count;
    const float log_span = (float)SDL_log(max_bin) - (float)SDL_log(min_bin);

    for (int bar = 0; bar < bar_count; bar++)
    {
        float start_log = (float)SDL_log(min_bin) + log_span * (float)bar / (float)bar_count;
        float end_log = (float)SDL_log(min_bin) + log_span * (float)(bar + 1) / (float)bar_count;

        int start_bin = (int)SDL_floor(SDL_exp(start_log) - 0.5f);
        int end_bin = (int)SDL_ceil(SDL_exp(end_log) - 0.5f);

        if (start_bin < 1)
        {
            start_bin = 1;
        }
        if (end_bin <= start_bin)
        {
            end_bin = start_bin + 1;
        }
        if (end_bin > analyzer->half_size)
        {
            end_bin = analyzer->half_size;
        }

        /* 首尾条相接，保证全覆盖 */
        if (bar > 0 && start_bin < analyzer->bar_end_bin[bar - 1])
        {
            start_bin = analyzer->bar_end_bin[bar - 1];
            if (end_bin <= start_bin)
            {
                end_bin = start_bin + 1;
            }
            if (end_bin > analyzer->half_size)
            {
                end_bin = analyzer->half_size;
                if (start_bin >= end_bin)
                {
                    start_bin = end_bin - 1;
                }
            }
        }

        analyzer->bar_start_bin[bar] = start_bin;
        analyzer->bar_end_bin[bar] = end_bin;
    }
}

struct audio_fft_s* audio_fft_create(int fft_size, int bar_count)
{
    if (fft_size < 256 || (fft_size & (fft_size - 1)) != 0 || bar_count < 4)
    {
        return NULL;
    }

    struct audio_fft_s* analyzer = (struct audio_fft_s*)yia_calloc(1, sizeof(struct audio_fft_s));
    if (analyzer == NULL)
    {
        return NULL;
    }

    analyzer->fft_size = fft_size;
    analyzer->half_size = fft_size / 2;
    analyzer->bar_count = bar_count;
    analyzer->sensitivity = 1.0f;

    analyzer->window_samples = (float*)yia_calloc((size_t)fft_size, sizeof(float));
    analyzer->waveform = (float*)yia_calloc((size_t)fft_size, sizeof(float));
    analyzer->fft_real = (float*)yia_calloc((size_t)fft_size, sizeof(float));
    analyzer->fft_imag = (float*)yia_calloc((size_t)fft_size, sizeof(float));
    analyzer->hann_window = (float*)yia_calloc((size_t)fft_size, sizeof(float));
    analyzer->bit_reverse = (int*)yia_calloc((size_t)fft_size, sizeof(int));
    analyzer->twiddle_real = (float*)yia_calloc((size_t)analyzer->half_size, sizeof(float));
    analyzer->twiddle_imag = (float*)yia_calloc((size_t)analyzer->half_size, sizeof(float));
    analyzer->bin_magnitude = (float*)yia_calloc((size_t)analyzer->half_size, sizeof(float));
    analyzer->bar_start_bin = (int*)yia_calloc((size_t)bar_count, sizeof(int));
    analyzer->bar_end_bin = (int*)yia_calloc((size_t)bar_count, sizeof(int));
    analyzer->raw_values = (float*)yia_calloc((size_t)bar_count, sizeof(float));
    analyzer->bars = (float*)yia_calloc((size_t)bar_count, sizeof(float));
    analyzer->peak = (float*)yia_calloc((size_t)bar_count, sizeof(float));
    analyzer->peak_velocity = (float*)yia_calloc((size_t)bar_count, sizeof(float));

    if (analyzer->window_samples == NULL || analyzer->waveform == NULL || analyzer->fft_real == NULL ||
        analyzer->hann_window == NULL || analyzer->bit_reverse == NULL ||
        analyzer->twiddle_real == NULL || analyzer->twiddle_imag == NULL ||
        analyzer->bin_magnitude == NULL ||
        analyzer->bar_start_bin == NULL || analyzer->bar_end_bin == NULL ||
        analyzer->raw_values == NULL || analyzer->bars == NULL ||
        analyzer->peak == NULL || analyzer->peak_velocity == NULL)
    {
        audio_fft_destroy(analyzer);
        return NULL;
    }

    /* Hann 窗 */
    for (int i = 0; i < fft_size; i++)
    {
        analyzer->hann_window[i] = 0.5f - 0.5f * (float)SDL_cos(2.0 * 3.14159265358979323846 * (double)i / (double)(fft_size - 1));
    }

    /* 位反转表 */
    int bits = 0;
    while ((1 << bits) < fft_size)
    {
        bits++;
    }
    for (int i = 0; i < fft_size; i++)
    {
        int reversed = 0;
        for (int b = 0; b < bits; b++)
        {
            if (i & (1 << b))
            {
                reversed |= 1 << (bits - 1 - b);
            }
        }
        analyzer->bit_reverse[i] = reversed;
    }

    /* 旋转因子表：W_k = exp(-2πi·k/N)，各蝶形级共用（查表代替每次三角函数） */
    for (int k = 0; k < analyzer->half_size; k++)
    {
        double angle = -2.0 * 3.14159265358979323846 * (double)k / (double)fft_size;
        analyzer->twiddle_real[k] = (float)SDL_cos(angle);
        analyzer->twiddle_imag[k] = (float)SDL_sin(angle);
    }

    /* 对数频段映射：跳过直流附近，最高到 Nyquist。
       使用 index 映射保证每条至少 1 个 bin。 */
    rebuild_bar_mapping(analyzer);

    return analyzer;
}

void audio_fft_destroy(struct audio_fft_s* analyzer)
{
    if (analyzer == NULL)
    {
        return;
    }
    yia_free(analyzer->window_samples);
    yia_free(analyzer->waveform);
    yia_free(analyzer->fft_real);
    yia_free(analyzer->fft_imag);
    yia_free(analyzer->hann_window);
    yia_free(analyzer->bit_reverse);
    yia_free(analyzer->twiddle_real);
    yia_free(analyzer->twiddle_imag);
    yia_free(analyzer->bin_magnitude);
    yia_free(analyzer->bar_start_bin);
    yia_free(analyzer->bar_end_bin);
    yia_free(analyzer->raw_values);
    yia_free(analyzer->bars);
    yia_free(analyzer->peak);
    yia_free(analyzer->peak_velocity);
    yia_free(analyzer);
}

/* 运行期调整频谱条数：保留滑动窗口与波形数据，只重建 bin 映射与条状态，
   替代 destroy+create（后者会清空窗口导致缩放时频谱闪断）。
   任一步内存分配失败都保持原状态不变，返回 -1。 */
int audio_fft_set_bar_count(struct audio_fft_s* analyzer, int bar_count)
{
    if (analyzer == NULL || bar_count < 4)
    {
        return -1;
    }

    int* start_bin = (int*)yia_calloc((size_t)bar_count, sizeof(int));
    int* end_bin = (int*)yia_calloc((size_t)bar_count, sizeof(int));
    float* raw = (float*)yia_calloc((size_t)bar_count, sizeof(float));
    float* bars = (float*)yia_calloc((size_t)bar_count, sizeof(float));
    float* peak = (float*)yia_calloc((size_t)bar_count, sizeof(float));
    float* peak_velocity = (float*)yia_calloc((size_t)bar_count, sizeof(float));

    if (start_bin == NULL || end_bin == NULL || raw == NULL || bars == NULL ||
        peak == NULL || peak_velocity == NULL)
    {
        yia_free(start_bin);
        yia_free(end_bin);
        yia_free(raw);
        yia_free(bars);
        yia_free(peak);
        yia_free(peak_velocity);
        return -1;
    }

    yia_free(analyzer->bar_start_bin);
    yia_free(analyzer->bar_end_bin);
    yia_free(analyzer->raw_values);
    yia_free(analyzer->bars);
    yia_free(analyzer->peak);
    yia_free(analyzer->peak_velocity);

    analyzer->bar_start_bin = start_bin;
    analyzer->bar_end_bin = end_bin;
    analyzer->raw_values = raw;
    analyzer->bars = bars;
    analyzer->peak = peak;
    analyzer->peak_velocity = peak_velocity;
    analyzer->bar_count = bar_count;

    rebuild_bar_mapping(analyzer);
    analyzer->energy = 0.0f;
    return 0;
}

/* 执行一次完整的窗口分析并更新 bin 幅值 */
static void analyze_window(struct audio_fft_s* analyzer)
{
    const int size = analyzer->fft_size;
    float sum_squared = 0.0f;

    /* 直流分量估计后去除，避免偏置抬高噪声底 */
    for (int i = 0; i < size; i++)
    {
        sum_squared += analyzer->window_samples[i];
    }
    float dc = sum_squared / (float)size;

    for (int i = 0; i < size; i++)
    {
        analyzer->fft_real[i] = (analyzer->window_samples[i] - dc) * analyzer->hann_window[i];
        analyzer->fft_imag[i] = 0.0f;
    }

    fft_radix2_inplace(analyzer->fft_real, analyzer->fft_imag, size,
                       analyzer->bit_reverse, analyzer->twiddle_real, analyzer->twiddle_imag);

    /* 归一化：Hann 相干增益 0.5，幅度谱 2/N */
    const float normalize = 2.0f / (float)size / 0.5f;

    for (int bin = 0; bin < analyzer->half_size; bin++)
    {
        float magnitude = SDL_sqrtf(analyzer->fft_real[bin] * analyzer->fft_real[bin] +
                                    analyzer->fft_imag[bin] * analyzer->fft_imag[bin]) * normalize;
        /* 感知映射：低频信号天然更强，用对数压缩让中高频可见 */
        float db_scale = 1.0f + (float)SDL_log10(1.0f + magnitude * 9.0f) / 1.0f;
        float value = magnitude * (0.35f + 0.65f * db_scale);
        analyzer->bin_magnitude[bin] = value;
    }

    /* 归并为频谱条（取范围内最大 bin，取 max 比平均更锐利好看） */
    for (int bar = 0; bar < analyzer->bar_count; bar++)
    {
        float maximum = 0.0f;
        for (int bin = analyzer->bar_start_bin[bar]; bin < analyzer->bar_end_bin[bar]; bin++)
        {
            if (analyzer->bin_magnitude[bin] > maximum)
            {
                maximum = analyzer->bin_magnitude[bin];
            }
        }
        analyzer->raw_values[bar] = maximum;
    }
}

void audio_fft_push_samples(struct audio_fft_s* analyzer, const float* interleaved_frames, int frame_count)
{
    if (analyzer == NULL || interleaved_frames == NULL || frame_count <= 0)
    {
        return;
    }

    const int size = analyzer->fft_size;
    const int hop = size / 2;   /* 50% 重叠，兼顾流畅与开销 */

    for (int frame = 0; frame < frame_count; frame++)
    {
        float mono = (interleaved_frames[frame * 2 + 0] + interleaved_frames[frame * 2 + 1]) * 0.5f;
        analyzer->window_samples[analyzer->window_fill++] = mono;

        analyzer->waveform[analyzer->waveform_head] = mono;
        analyzer->waveform_head = (analyzer->waveform_head + 1) % analyzer->fft_size;
        if (analyzer->waveform_count < analyzer->fft_size)
        {
            analyzer->waveform_count++;
        }

        if (analyzer->window_fill >= size)
        {
            analyze_window(analyzer);
            /* 滑动：保留后一半 */
            yia_memmove(analyzer->window_samples,
                        analyzer->window_samples + hop,
                        (size_t)hop * sizeof(float));
            analyzer->window_fill = hop;
        }
    }
}

void audio_fft_mark_idle(struct audio_fft_s* analyzer, double delta_seconds)
{
    if (analyzer == NULL)
    {
        return;
    }
    (void)delta_seconds;
    /* 无新数据：清空瞬时值，update 会自然把平滑值衰减到 0 */
    yia_memset(analyzer->raw_values, 0, (size_t)analyzer->bar_count * sizeof(float));
}

void audio_fft_update(struct audio_fft_s* analyzer, double delta_seconds, float attack, float release)
{
    if (analyzer == NULL)
    {
        return;
    }

    float dt = (float)SDL_clamp(delta_seconds, 1.0f / 240.0f, 0.1f);
    float attack_rate = SDL_clamp(attack, 0.05f, 1.0f) * dt * 30.0f;
    float release_rate = 1.0f - (float)SDL_pow(1.0 - (double)SDL_clamp(release, 0.5f, 0.995f), (double)(dt * 60.0f));
    float energy_sum = 0.0f;

    for (int bar = 0; bar < analyzer->bar_count; bar++)
    {
        float target = analyzer->raw_values[bar] * analyzer->sensitivity;
        float current = analyzer->bars[bar];

        if (target > current)
        {
            current += (target - current) * SDL_min(1.0f, attack_rate);
        }
        else
        {
            current -= current * release_rate * 0.35f;
        }
        if (current < 0.0001f)
        {
            current = 0.0f;
        }
        analyzer->bars[bar] = current;

        /* 峰值：重力下落的小帽 */
        float* peak = &analyzer->peak[bar];
        if (current >= *peak)
        {
            *peak = current;
            analyzer->peak_velocity[bar] = 0.0f;
        }
        else
        {
            analyzer->peak_velocity[bar] += 2.6f * dt;
            *peak -= analyzer->peak_velocity[bar] * dt;
            if (*peak < current)
            {
                *peak = current;
                analyzer->peak_velocity[bar] = 0.0f;
            }
        }

        energy_sum += current;
    }

    analyzer->energy = SDL_clamp(energy_sum / (float)analyzer->bar_count * 1.6f, 0.0f, 1.0f);
}

const float* audio_fft_get_bars(const struct audio_fft_s* analyzer)
{
    return analyzer != NULL ? analyzer->bars : NULL;
}

int audio_fft_get_bar_count(const struct audio_fft_s* analyzer)
{
    return analyzer != NULL ? analyzer->bar_count : 0;
}

const float* audio_fft_get_peaks(const struct audio_fft_s* analyzer)
{
    return analyzer != NULL ? analyzer->peak : NULL;
}

float audio_fft_get_energy(const struct audio_fft_s* analyzer)
{
    return analyzer != NULL ? analyzer->energy : 0.0f;
}

int audio_fft_get_waveform(const struct audio_fft_s* analyzer, float* out, int max_count)
{
    if (analyzer == NULL || out == NULL || max_count <= 0)
    {
        return 0;
    }

    int count = SDL_min(max_count, analyzer->waveform_count);
    int start = analyzer->waveform_head - count;
    while (start < 0)
    {
        start += analyzer->fft_size;
    }

    for (int i = 0; i < count; i++)
    {
        out[i] = analyzer->waveform[(start + i) % analyzer->fft_size];
    }
    return count;
}

void audio_fft_reset(struct audio_fft_s* analyzer)
{
    if (analyzer == NULL)
    {
        return;
    }
    yia_memset(analyzer->window_samples, 0, (size_t)analyzer->fft_size * sizeof(float));
    analyzer->window_fill = 0;
    analyzer->waveform_head = 0;
    analyzer->waveform_count = 0;
    yia_memset(analyzer->raw_values, 0, (size_t)analyzer->bar_count * sizeof(float));
    for (int bar = 0; bar < analyzer->bar_count; bar++)
    {
        analyzer->bars[bar] = 0.0f;
        analyzer->peak[bar] = 0.0f;
        analyzer->peak_velocity[bar] = 0.0f;
    }
    analyzer->energy = 0.0f;
}

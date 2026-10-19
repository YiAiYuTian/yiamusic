#ifndef YIA_AUDIO_FFT_H
#define YIA_AUDIO_FFT_H

#include <SDL3/SDL.h>

/*
 * FFT 频谱分析模块（内部基-2 FFT 完全自实现，不依赖外部库）：
 * 输入 PCM 采样（float 交织立体声），输出归一化频域幅值条，
 * 内置上升平滑 / 下降衰减 / 峰值保持，供渲染层直接使用。
 */

struct audio_fft_s;

/* 创建 FFT 分析器；bar_count 为输出频谱条数，fft_size 为分析窗口点数（2 的幂） */
struct audio_fft_s* audio_fft_create(int fft_size, int bar_count);

void audio_fft_destroy(struct audio_fft_s* analyzer);

/*
 * 喂入一段 PCM（交织 float 立体声，frame_count 帧）。
 * 内部按滑动窗口累积，窗口满后执行 FFT 并更新频谱幅值。
 * 在音频线程之外（主线程每帧）调用。
 */
void audio_fft_push_samples(struct audio_fft_s* analyzer, const float* interleaved_frames, int frame_count);

/* 音频暂停时调用：让频谱自然衰减到 0 */
void audio_fft_mark_idle(struct audio_fft_s* analyzer, double delta_seconds);

/* 每帧驱动：平滑 / 衰减 / 峰值下落更新，delta_seconds 为帧间隔 */
void audio_fft_update(struct audio_fft_s* analyzer, double delta_seconds, float attack, float release);

/* 取当前频谱幅值数组（长度 = bar_count，0..1 已归一化） */
const float* audio_fft_get_bars(const struct audio_fft_s* analyzer);
int audio_fft_get_bar_count(const struct audio_fft_s* analyzer);

/* 取峰值保持数组（与 bars 等长，用于绘制峰值小帽） */
const float* audio_fft_get_peaks(const struct audio_fft_s* analyzer);

/* 整体能量估计 0..1（可用于呼吸灯、辉光强度等） */
float audio_fft_get_energy(const struct audio_fft_s* analyzer);

/* 取最近的时域波形（单声道，按时间从旧到新），返回实际写入数量 */
int audio_fft_get_waveform(const struct audio_fft_s* analyzer, float* out, int max_count);

/* 清空内部窗口（切歌时调用） */
void audio_fft_reset(struct audio_fft_s* analyzer);

/* 运行期调整频谱条数（窗口宽度变化时使用）；成功返回 0，失败返回 -1 且状态不变。
 * 与 destroy+create 不同：保留滑动窗口与波形数据，仅重建 bin 映射与条状态。 */
int audio_fft_set_bar_count(struct audio_fft_s* analyzer, int bar_count);

#endif /* YIA_AUDIO_FFT_H */

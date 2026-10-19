#ifndef YIA_AUDIO_EQ_H
#define YIA_AUDIO_EQ_H

/*
 * 10 段均衡器（RBJ Audio EQ Cookbook，peaking 滤波器）：
 * - 固定频段 31.25 / 62.5 / 125 / 250 / 500 / 1k / 2k / 4k / 8k / 16k Hz，Q=1
 * - 每段为独立二阶 IIR（直接 II 型），双通道状态分离（交织立体声）
 * - preamp 为整体线性增益（dB）
 * - 全部处理在解码线程就地完成（写 PCM 环之前），不触碰实时回调
 * - 开启/关闭为原子标志，随时可切换（状态保留，切换无瞬态）
 *
 * 错误处理：create 失败返回 NULL；process 对 NULL/关闭状态直通。
 */

#define YIA_EQ_BAND_COUNT 10

/* 不透明结构 */
struct audio_eq_s;

/*
 * 创建均衡器：gain_db[YIA_EQ_BAND_COUNT] 各段增益（-12..+12 dB，0 = 直通段），
 * preamp_db 整体增益（-12..+12 dB）。采样率须与播放 PCM 一致（48k）。
 * 失败（内存不足）返回 NULL，调用方应保持直通并记日志。
 */
struct audio_eq_s* audio_eq_create(int sample_rate, const float gain_db[YIA_EQ_BAND_COUNT], float preamp_db);

/* 销毁并释放 */
void audio_eq_destroy(struct audio_eq_s* eq);

/* 就地处理交织 float 立体声（frame_count 帧）；eq 为 NULL 或关闭时直通 */
void audio_eq_process(struct audio_eq_s* eq, float* frames, int frame_count);

/* 清空全部滤波器状态（seek / 切歌后调用，避免瞬态） */
void audio_eq_reset(struct audio_eq_s* eq);

/* 开关（原子，解码线程与主线程安全） */
void audio_eq_set_enabled(struct audio_eq_s* eq, int enabled);

/*
 * 运行时重设增益（10 段 + preamp，dB）：重算全部系数并清空滤波器状态，
 * 切换无瞬态。调用方必须保证与 audio_eq_process 互斥
 * （播放器层经 data_mutex 隔离解码线程）。
 */
void audio_eq_set_gain(struct audio_eq_s* eq, const float gain_db[YIA_EQ_BAND_COUNT], float preamp_db);

/* 读取当前生效的增益设置（未挂 EQ / out_gain 为空时输出全 0 / 0） */
void audio_eq_get_gain(const struct audio_eq_s* eq, float out_gain[YIA_EQ_BAND_COUNT], float* out_preamp);

#endif /* YIA_AUDIO_EQ_H */

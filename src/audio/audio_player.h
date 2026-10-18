#ifndef YIA_AUDIO_PLAYER_H
#define YIA_AUDIO_PLAYER_H

#include "audio_decoder.h"
#include "audio_eq.h"

/*
 * SDL 音频输出模块：
 * - SDL_OpenAudioDeviceStream 打开默认播放设备（48kHz / float / 立体声）
 * - 独立解码线程把 FFmpeg 解码结果填进 PCM 环形队列（高水位 refill），
 *   可选的均衡器（audio_eq）在写环之前就地处理解码帧
 * - 回调线程只从环形队列取数输出（绝不解码，杜绝 underrun）
 * - 主线程通过 SDL_LockAudioStream 与回调线程互斥
 * - 维护播放位置（秒）、音量、暂停/继续、按秒 seek
 * - 提供频谱采样环形队列（回调写入，主线程取走喂 FFT）
 */

enum audio_play_state
{
    AUDIO_STATE_STOPPED = 0,
    AUDIO_STATE_PLAYING = 1,
    AUDIO_STATE_PAUSED = 2
};

struct audio_player;

struct audio_player* audio_player_create(void);
void audio_player_destroy(struct audio_player* player);

/* 装载解码器并立即开始播放（接管 decoder 的所有权）；成功返回 0 */
int audio_player_load(struct audio_player* player, struct audio_decoder* decoder);

/* ---- 无缝接歌（gapless） ----
 * 预置"下一首"解码器：当前曲自然播完时解码线程直接切换继续填环，
 * 音频输出零间隙（不经过主线程 load / 不清空 PCM 队列）。
 * 接管 decoder 的所有权；传 NULL = 取消无缝接歌（播放器会释放旧 next）。 */
void audio_player_set_next(struct audio_player* player, struct audio_decoder* decoder);

/* 查询并消费"已自动切到下一首"标志；返回 1 表示解码线程已完成切换，
 * 主线程随后应刷新曲目元数据 / 歌词 / 列表高亮等状态。 */
int audio_player_take_gapless(struct audio_player* player);

/* 取走尚未被无缝消费的 next 解码器并取消无缝接歌（供手动切歌复用预载）；
 * 返回 NULL 表示当前没有预置的下一首。 */
struct audio_decoder* audio_player_consume_next(struct audio_player* player);

/* 当前解码器指针（只读元数据用；归播放器所有，勿释放） */
const struct audio_decoder* audio_player_get_decoder(struct audio_player* player);

/* ---- 均衡器 ----
 * 挂载 EQ（指针借用，所有权归调用方；NULL = 摘除）。
 * 解码线程在写 PCM 环前就地处理；seek/切歌自动清滤波器状态。
 * 调用方可随时用 audio_eq_set_enabled 开关（原子，线程安全）。 */
void audio_player_set_eq(struct audio_player* player, struct audio_eq* eq);

/* 运行时重设 EQ 增益（10 段 + preamp，dB）：经播放器互斥锁与解码线程隔离，
   内部重算系数并清状态（切换无瞬态）；player 未挂 EQ 时静默忽略 */
void audio_player_set_eq_gain(struct audio_player* player, const float gain_db[10], float preamp_db);

/* 读取当前生效的 EQ 增益设置（未挂 EQ 时输出全 0 / 0） */
void audio_player_get_eq_gain(struct audio_player* player, float out_gain[10], float* out_preamp);

/* 卸载当前歌曲（停止播放并释放解码器） */
void audio_player_unload(struct audio_player* player);

void audio_player_play(struct audio_player* player);
void audio_player_pause(struct audio_player* player);
void audio_player_stop(struct audio_player* player);

void audio_player_set_volume(struct audio_player* player, float volume);

/* DSP 音频处理槽位（解码线程 EQ 后调用；fn=NULL 清除；userdata 透传） */
void audio_player_set_dsp(struct audio_player* player, void (*fn)(void*, float*, int), void* userdata);
float audio_player_get_volume(struct audio_player* player);

/* 播放速度（0.5~2.0 变速，音调不变由 SDL 流内部重采样） */
void audio_player_set_speed(struct audio_player* player, float speed);
float audio_player_get_speed(struct audio_player* player);

/*
 * 当前曲目音频格式快照：码率 bps / 采样率 / 声道数 / codec 短名。
 * 无曲目返回 0（各 out 写 0 / "?"）。
 */
int audio_player_get_format(struct audio_player* player,
                            int* out_bit_rate, int* out_sample_rate,
                            int* out_channels, const char** out_codec);

/* 跳转到指定秒数；成功返回 0 */
int audio_player_seek(struct audio_player* player, double seconds);

double audio_player_get_position(struct audio_player* player);
double audio_player_get_duration(struct audio_player* player);
enum audio_play_state audio_player_get_state(struct audio_player* player);

/*
 * 频谱采样：把回调线程写入的 PCM 采样取走（最多 max_frames 帧），
 * 返回实际取到的帧数。主线程每帧调用并喂给 audio_fft。
 */
int audio_player_drain_tap(struct audio_player* player, float* buffer, int max_frames);

/* 当前曲目是否已播放到末尾（用于自动切歌），读取后需 clear */
int audio_player_is_end_reached(struct audio_player* player);
void audio_player_clear_end(struct audio_player* player);

#endif /* YIA_AUDIO_PLAYER_H */

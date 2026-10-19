#ifndef YIA_AUDIO_DECODER_H
#define YIA_AUDIO_DECODER_H

#include <SDL3/SDL.h>

/*
 * FFmpeg 音频解码模块（内部实现完全隐藏）：
 * 打开音频文件、解码帧并重采样为固定格式 PCM（48kHz / 立体声 / float 交织），
 * 读取歌曲元数据（标题 / 艺术家 / 专辑 / 时长），支持按秒 seek。
 */

/* 播放器与频谱统一使用的输出 PCM 格式 */
#define YIA_AUDIO_SAMPLE_RATE   48000
#define YIA_AUDIO_CHANNELS      2
#define YIA_AUDIO_BYTES_PER_FRAME ((int)sizeof(float) * YIA_AUDIO_CHANNELS)

#define YIA_DECODER_META_MAX 256

/* 不透明解码器结构，细节全部在 .c 内部 */
struct audio_decoder_s;

/*
 * 打开音频文件（path 为 UTF-8）。成功返回 0 并写出 *decoder；
 * 失败返回 -1（文件不存在 / 无音频流 / 解码器打开失败等）。
 */
int audio_decoder_open(struct audio_decoder_s** decoder, const char* path);

/* 关闭并释放全部 FFmpeg 资源，*decoder 置空 */
void audio_decoder_close(struct audio_decoder_s** decoder);

/*
 * 解码并重采样最多 want_frames 帧（交织 float 立体声）写入 buffer。
 * 返回实际写入帧数；返回 0 表示已到文件末尾（seek 之前不会再有数据）。
 */
int audio_decoder_read(struct audio_decoder_s* decoder, float* buffer, int want_frames);

/* 跳转到指定秒数（关键帧对齐），成功返回 0 */
int audio_decoder_seek(struct audio_decoder_s* decoder, double seconds);

double audio_decoder_get_duration(const struct audio_decoder_s* decoder);
const char* audio_decoder_get_title(const struct audio_decoder_s* decoder);
const char* audio_decoder_get_artist(const struct audio_decoder_s* decoder);
const char* audio_decoder_get_album(const struct audio_decoder_s* decoder);

/*
 * 音频格式：码率 bps（未知为 0）/ 采样率 / 声道数 / codec 短名（如 "flac"）。
 * decoder 无效时返回 0。
 */
int audio_decoder_get_format(const struct audio_decoder_s* decoder,
                             int* out_bit_rate, int* out_sample_rate,
                             int* out_channels, const char** out_codec);

/*
 * 提取内嵌封面图（attached_pic），解码为 RGBA（随 decoder 生命周期只读借用）。
 * 无封面返回 NULL。out_w/out_h 输出尺寸。
 */
unsigned char* audio_decoder_load_album_art(const struct audio_decoder_s* decoder,
                                            int* out_w, int* out_h);

#endif /* YIA_AUDIO_DECODER_H */

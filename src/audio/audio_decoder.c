#include "audio/audio_decoder.h"
#include "utils/std.h"
#include "utils/utils.h"
#include "utils/memory.h"
#include "utils/logger.h"
#include "utils/memory.h"

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>
#include <libavutil/opt.h>
#include <libavutil/dict.h>
#include <libavutil/channel_layout.h>
#include <libswscale/swscale.h>

struct audio_decoder_s
{
    AVFormatContext* format_context;
    AVCodecContext* codec_context;
    AVStream* stream;
    int stream_index;

    SwrContext* resampler;
    AVPacket* packet;
    AVFrame* frame;

    SDL_IOStream* io;           /* 文件 IO 走 SDL（原生 UTF-8 路径），FFmpeg 只见数据流 */
    AVIOContext* avio;

    int end_of_file;            /* 已向解码器送入 flush */
    int decoder_drained;        /* 解码器内部帧也取空 */

    unsigned char* album_rgba;   /* 内嵌封面（RGBA，av_malloc，随 decoder 释放） */
    int album_w;
    int album_h;

    double duration;
    char title[YIA_DECODER_META_MAX];
    char artist[YIA_DECODER_META_MAX];
    char album[YIA_DECODER_META_MAX];
};

/* ---------- 自定义 AVIO：让 FFmpeg 通过 SDL_IOStream 读文件 ---------- */

static int avio_read_packet(void* opaque, uint8_t* buffer, int buffer_size)
{
    int read_bytes = (int)yia_io_read((SDL_IOStream*)opaque, buffer, (size_t)buffer_size);
    return read_bytes > 0 ? read_bytes : AVERROR_EOF;
}

static int64_t avio_seek_packet(void* opaque, int64_t offset, int whence)
{
    SDL_IOStream* io = (SDL_IOStream*)opaque;

    /* FFmpeg 会在 whence 上 OR 一个 AVSEEK_FORCE 标志，必须先剥离 */
    whence &= ~AVSEEK_FORCE;

    if (whence == AVSEEK_SIZE)
    {
        return (int64_t)yia_io_size(io);
    }

    Sint64 result = 0;
    if (whence == SEEK_SET)
    {
        result = yia_io_seek(io, (Sint64)offset, YIA_IO_SEEK_SET);
    }
    else if (whence == SEEK_CUR)
    {
        result = yia_io_seek(io, (Sint64)offset, YIA_IO_SEEK_CUR);
    }
    else if (whence == SEEK_END)
    {
        result = yia_io_seek(io, (Sint64)offset, YIA_IO_SEEK_END);
    }
    else
    {
        return AVERROR(EINVAL);
    }
    return result < 0 ? AVERROR(EIO) : (int64_t)result;
}

static void copy_metadata(char* destination, int destination_size, const AVDictionary* dictionary, const char* key)
{
    const AVDictionaryEntry* entry = NULL;

    if (dictionary != NULL)
    {
        entry = av_dict_get(dictionary, key, NULL, 0);
    }
    if (entry != NULL && entry->value != NULL && entry->value[0] != '\0')
    {
        /* 国内播放器/抓轨工具常把 ID3/Vorbis 标签写成 GBK：非法 UTF-8 时按 GBK 转换 */
        if (utils_utf8_valid(entry->value))
        {
            yia_strlcpy(destination, entry->value, (size_t)destination_size);
        }
        else
        {
            char* converted = utils_gbk_to_utf8(entry->value);
            if (converted != NULL)
            {
                yia_strlcpy(destination, converted, (size_t)destination_size);
                yia_free(converted);
                LOG_INFO("decoder: 元数据 %s 非 UTF-8，已按 GBK 转换", key);
            }
            else
            {
                yia_strlcpy(destination, entry->value, (size_t)destination_size);
            }
        }
    }
    else
    {
        destination[0] = '\0';
    }
}

/* 按当前解码器参数创建重采样器（打开与 seek 后都要调用） */
static int rebuild_resampler(struct audio_decoder_s* decoder)
{
    AVChannelLayout output_layout = AV_CHANNEL_LAYOUT_STEREO;

    if (decoder->resampler != NULL)
    {
        swr_free(&decoder->resampler);
    }

    if (swr_alloc_set_opts2(&decoder->resampler,
                            &output_layout, AV_SAMPLE_FMT_FLT, YIA_AUDIO_SAMPLE_RATE,
                            &decoder->codec_context->ch_layout,
                            decoder->codec_context->sample_fmt,
                            decoder->codec_context->sample_rate,
                            0, NULL) < 0)
    {
        decoder->resampler = NULL;
        return -1;
    }

    if (swr_init(decoder->resampler) < 0)
    {
        swr_free(&decoder->resampler);
        return -1;
    }
    return 0;
}

int audio_decoder_open(struct audio_decoder_s** decoder, const char* path)
{
    struct audio_decoder_s* result = (struct audio_decoder_s*)yia_calloc(1, sizeof(struct audio_decoder_s));
    const AVCodec* codec = NULL;
    int ret;

    *decoder = NULL;
    if (result == NULL)
    {
        return -1;
    }

    int is_url = utils_is_url(path);

    if (is_url)
    {
        /* 网络流：走 FFmpeg 原生协议（http/https/ICY），不建自定义 AVIO */
        avformat_network_init();
        ret = avformat_open_input(&result->format_context, path, NULL, NULL);
    }
    else
    {
        /* 文件 IO 走 SDL：UTF-8 路径原生支持，绕开 FFmpeg Windows 路径编码问题 */
        result->io = yia_io_open(path, "rb");
        if (result->io == NULL)
        {
            LOG_ERROR("decoder: 无法打开 %s (%s)", path, SDL_GetError());

            audio_decoder_close(&result);
            return -1;
        }

        /* 缓冲在探测阶段可能被 FFmpeg 替换/释放，所有权归 AVIOContext，关闭时统一释放 */
        unsigned char* avio_buffer = (unsigned char*)av_malloc(64 * 1024);
        result->avio = avio_alloc_context(avio_buffer, 64 * 1024,
                                          0, result->io,
                                          avio_read_packet, NULL, avio_seek_packet);
        if (result->avio == NULL)
        {
            LOG_ERROR("decoder: 创建 AVIO 失败");

            av_free(avio_buffer);   /* avio_alloc_context 失败：缓冲未被接管，须自行释放 */

            audio_decoder_close(&result);
            return -1;
        }

        result->avio->direct = 1;

        result->format_context = avformat_alloc_context();
        if (result->format_context == NULL)
        {
            audio_decoder_close(&result);
            return -1;
        }
        result->format_context->pb = result->avio;

        /* 文件名留空：格式探测完全基于内容 */
        ret = avformat_open_input(&result->format_context, "", NULL, NULL);
    }
    if (ret < 0)
    {
        char error[AV_ERROR_MAX_STRING_SIZE];
        av_strerror(ret, error, sizeof(error));
        LOG_ERROR("decoder: 无法打开 %s (%s)", path, error);

        audio_decoder_close(&result);
        return -1;
    }

    if (avformat_find_stream_info(result->format_context, NULL) < 0)
    {
        LOG_ERROR("decoder: 读取流信息失败 %s", path);

        audio_decoder_close(&result);
        return -1;
    }

    result->stream_index = -1;
    for (unsigned int i = 0; i < result->format_context->nb_streams; i++)
    {
        if (result->format_context->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
        {
            result->stream_index = (int)i;
            result->stream = result->format_context->streams[i];
            break;
        }
    }
    if (result->stream_index < 0)
    {
        LOG_INFO("decoder: 文件中没有音频流 %s", path);

        audio_decoder_close(&result);
        return -1;
    }

    codec = avcodec_find_decoder(result->stream->codecpar->codec_id);
    if (codec == NULL)
    {
        LOG_INFO("decoder: 找不到解码器 (codec_id=%d)", (int)result->stream->codecpar->codec_id);

        audio_decoder_close(&result);
        return -1;
    }

    result->codec_context = avcodec_alloc_context3(codec);
    if (result->codec_context == NULL)
    {
        audio_decoder_close(&result);
        return -1;
    }

    if (avcodec_parameters_to_context(result->codec_context, result->stream->codecpar) < 0)
    {
        LOG_ERROR("decoder: 复制解码参数失败");

        audio_decoder_close(&result);
        return -1;
    }
    result->codec_context->pkt_timebase = result->stream->time_base;

    if (avcodec_open2(result->codec_context, codec, NULL) < 0)
    {
        LOG_ERROR("decoder: 打开解码器失败");

        audio_decoder_close(&result);
        return -1;
    }

    if (rebuild_resampler(result) < 0)
    {
        LOG_ERROR("decoder: 创建重采样器失败");

        audio_decoder_close(&result);
        return -1;
    }

    result->packet = av_packet_alloc();
    result->frame = av_frame_alloc();
    if (result->packet == NULL || result->frame == NULL)
    {
        audio_decoder_close(&result);
        return -1;
    }

    /* 时长：优先容器信息，其次流信息 */
    if (result->format_context->duration > 0)
    {
        result->duration = (double)result->format_context->duration / (double)AV_TIME_BASE;
    }
    else if (result->stream->duration > 0)
    {
        result->duration = (double)result->stream->duration * av_q2d(result->stream->time_base);
    }
    else
    {
        result->duration = 0.0;
    }

    /* 内嵌封面提取：找 attached_pic 流，图片 blob 经内存 AVIO 解码为 RGBA */
    for (unsigned int art_i = 0; art_i < result->format_context->nb_streams; art_i++)
    {
        AVStream* art_stream = result->format_context->streams[art_i];
        if (art_stream->codecpar->codec_type != AVMEDIA_TYPE_VIDEO ||
            !(art_stream->disposition & AV_DISPOSITION_ATTACHED_PIC) ||
            art_stream->attached_pic.size <= 0)
        {
            continue;
        }

        AVIOContext* art_pb = NULL;
        unsigned char* art_buffer = (unsigned char*)av_malloc(
            (size_t)art_stream->attached_pic.size + AV_INPUT_BUFFER_PADDING_SIZE);
        AVFormatContext* art_ctx = avformat_alloc_context();
        if (art_buffer == NULL || art_ctx == NULL)
        {
            av_freep(&art_buffer);
            avformat_free_context(art_ctx);
            break;
        }
        memcpy(art_buffer, art_stream->attached_pic.data, (size_t)art_stream->attached_pic.size);
        art_pb = avio_alloc_context(art_buffer, art_stream->attached_pic.size, 0,
                                    NULL, NULL, NULL, NULL);
        art_ctx->pb = art_pb;

        const AVCodec* art_codec = NULL;
        if (avformat_open_input(&art_ctx, "", NULL, NULL) == 0 &&
            avformat_find_stream_info(art_ctx, NULL) >= 0)
        {
            int video_index = av_find_best_stream(art_ctx, AVMEDIA_TYPE_VIDEO, -1, -1,
                                                  &art_codec, 0);
            AVCodecContext* art_codec_ctx =
                video_index >= 0 ? avcodec_alloc_context3(art_codec) : NULL;
            if (art_codec_ctx != NULL &&
                avcodec_parameters_to_context(art_codec_ctx,
                                              art_ctx->streams[video_index]->codecpar) >= 0 &&
                avcodec_open2(art_codec_ctx, art_codec, NULL) >= 0)
            {
                AVPacket* art_packet = av_packet_alloc();
                AVFrame* art_frame = av_frame_alloc();
                if (art_packet != NULL && art_frame != NULL &&
                    av_read_frame(art_ctx, art_packet) >= 0 &&
                    avcodec_send_packet(art_codec_ctx, art_packet) >= 0 &&
                    avcodec_receive_frame(art_codec_ctx, art_frame) >= 0)
                {
                    /* 封面仅用于 UI 展示（≤270px），上限 512 等比缩放：省内存/上传/显存 */
                    const int k_max_cover = 512;
                    int src_w = art_frame->width;
                    int src_h = art_frame->height;
                    int dst_w = src_w;
                    int dst_h = src_h;
                    if (src_w > k_max_cover || src_h > k_max_cover)
                    {
                        float ratio = (float)k_max_cover /
                                      (src_w > src_h ? (float)src_w : (float)src_h);
                        dst_w = (int)((float)src_w * ratio);
                        dst_h = (int)((float)src_h * ratio);
                        if (dst_w < 1) dst_w = 1;
                        if (dst_h < 1) dst_h = 1;
                    }
                    int rgba_stride = dst_w * 4;
                    unsigned char* rgba =
                        (unsigned char*)av_malloc((size_t)rgba_stride * dst_h);
                    struct SwsContext* sws = sws_getContext(
                        src_w, src_h, art_frame->format,
                        dst_w, dst_h, AV_PIX_FMT_RGBA,
                        SWS_BILINEAR, NULL, NULL, NULL);
                    if (rgba != NULL && sws != NULL)
                    {
                        uint8_t* dst[4] = { rgba, NULL, NULL, NULL };
                        int dst_stride[4] = { rgba_stride, 0, 0, 0 };
                        sws_scale(sws, (const uint8_t* const*)art_frame->data, art_frame->linesize, 0,
                                  src_h, dst, dst_stride);
                        result->album_rgba = rgba;
                        result->album_w = dst_w;
                        result->album_h = dst_h;
                        LOG_INFO("decoder: 封面已提取 %dx%d -> %dx%d",
                                 src_w, src_h, dst_w, dst_h);
                    }
                    else if (rgba != NULL)
                    {
                        av_free(rgba);
                    }
                    sws_freeContext(sws);
                }
                av_frame_free(&art_frame);
                av_packet_free(&art_packet);
                avcodec_free_context(&art_codec_ctx);
            }
            else if (art_codec_ctx != NULL)
            {
                avcodec_free_context(&art_codec_ctx);
            }
        }

        avformat_close_input(&art_ctx);
        /* 自定义 pb 的 buffer 归我们管理：close_input 不释放 */
        av_freep(&art_pb->buffer);
        avio_context_free(&art_pb);
        break;   /* 只要第一张封面 */
    }

    /* 元数据：容器级优先，其次流级 */
    copy_metadata(result->title, sizeof(result->title), result->format_context->metadata, "title");
    copy_metadata(result->artist, sizeof(result->artist), result->format_context->metadata, "artist");
    copy_metadata(result->album, sizeof(result->album), result->format_context->metadata, "album");

    if (result->title[0] == '\0')
    {
        copy_metadata(result->title, sizeof(result->title), result->stream->metadata, "title");
    }
    if (result->artist[0] == '\0')
    {
        copy_metadata(result->artist, sizeof(result->artist), result->stream->metadata, "artist");
    }
    if (result->album[0] == '\0')
    {
        copy_metadata(result->album, sizeof(result->album), result->stream->metadata, "album");
    }

    result->end_of_file = 0;
    result->decoder_drained = 0;

    LOG_INFO("decoder: 已打开 %s [%.1f kHz x %d ch, %.1f 秒]",

            path,
            result->codec_context->sample_rate / 1000.0,
            result->codec_context->ch_layout.nb_channels,
            result->duration);

    *decoder = result;
    return 0;
}

void audio_decoder_close(struct audio_decoder_s** decoder)
{
    if (decoder == NULL || *decoder == NULL)
    {
        return;
    }

    struct audio_decoder_s* target = *decoder;

    if (target->format_context != NULL)
    {
        avformat_close_input(&target->format_context);
    }
    if (target->avio != NULL)
    {
        /* 探测阶段 FFmpeg 可能已替换内部缓冲，释放它当前持有的那块 */
        av_freep(&target->avio->buffer);
        avio_context_free(&target->avio);
    }
    if (target->io != NULL)
    {
        yia_io_close(target->io);
        target->io = NULL;
    }
    if (target->resampler != NULL)
    {
        swr_free(&target->resampler);
    }
    if (target->album_rgba != NULL)
    {
        av_free(target->album_rgba);
        target->album_rgba = NULL;
    }
    if (target->packet != NULL)
    {
        av_packet_free(&target->packet);
    }
    if (target->frame != NULL)
    {
        av_frame_free(&target->frame);
    }
    if (target->codec_context != NULL)
    {
        avcodec_free_context(&target->codec_context);
    }
    yia_free(target);

    *decoder = NULL;
}

int audio_decoder_read(struct audio_decoder_s* decoder, float* buffer, int want_frames)
{
    int written = 0;
    int guard = 0;

    if (decoder == NULL || decoder->decoder_drained || want_frames <= 0)
    {
        return 0;
    }

    while (written < want_frames && guard++ < 8192)
    {
        /* 1) 先把重采样器里缓冲的样本榨出来 */
        if (decoder->resampler != NULL)
        {
            uint8_t* output_pointer = (uint8_t*)(buffer + (size_t)written * YIA_AUDIO_CHANNELS);
            int drained = swr_convert(decoder->resampler, &output_pointer,
                                      want_frames - written, NULL, 0);
            if (drained > 0)
            {
                written += drained;
                continue;
            }
            if (drained < 0)
            {
                break;
            }
        }

        /* 2) 取一个解码帧并送进重采样器 */
        int ret = avcodec_receive_frame(decoder->codec_context, decoder->frame);
        if (ret == 0)
        {
            if (decoder->resampler != NULL &&
                decoder->frame->nb_samples > 0)
            {
                uint8_t* output_pointer = (uint8_t*)(buffer + (size_t)written * YIA_AUDIO_CHANNELS);
                int converted = swr_convert(decoder->resampler, &output_pointer,
                                            want_frames - written,
                                            (const uint8_t**)decoder->frame->extended_data,
                                            decoder->frame->nb_samples);
                if (converted > 0)
                {
                    written += converted;
                }
                else if (converted < 0)
                {
                    av_frame_unref(decoder->frame);
                    break;
                }
                /* converted < nb_samples 时剩余样本留在 swr 内部，下轮循环取出 */
            }
            av_frame_unref(decoder->frame);
            continue;
        }

        if (ret == AVERROR(EAGAIN))
        {
            if (decoder->end_of_file)
            {
                /* flush 已送入、receive 返回 EAGAIN：不会自动出现 EOF 返回码，
                   标记取空并停止 */
                decoder->decoder_drained = 1;
                break;
            }

            ret = av_read_frame(decoder->format_context, decoder->packet);
            if (ret < 0)
            {
                decoder->end_of_file = 1;
                avcodec_send_packet(decoder->codec_context, NULL);
            }
            else
            {
                if (decoder->packet->stream_index == decoder->stream_index)
                {
                    avcodec_send_packet(decoder->codec_context, decoder->packet);
                }
                av_packet_unref(decoder->packet);
            }
            continue;
        }

        if (ret == AVERROR_EOF)
        {
            decoder->decoder_drained = 1;
        }
        break;
    }

    return written;
}

int audio_decoder_seek(struct audio_decoder_s* decoder, double seconds)
{
    if (decoder == NULL)
    {
        return -1;
    }

    if (decoder->duration > 0.0)
    {
        seconds = SDL_clamp(seconds, 0.0, decoder->duration);
    }

    int64_t micros = (int64_t)(seconds * 1000000.0 + 0.5);
    int64_t target = av_rescale_q(micros, (AVRational) { 1, 1000000 }, decoder->stream->time_base);

    if (avformat_seek_file(decoder->format_context, decoder->stream_index,
                           INT64_MIN, target, INT64_MAX, 0) < 0)
    {
        LOG_ERROR("decoder: seek 失败 (%.2f 秒)", seconds);

        return -1;
    }

    avcodec_flush_buffers(decoder->codec_context);

    /* 重采样器里可能残留旧位置的样本，重建以丢弃 */
    if (rebuild_resampler(decoder) < 0)
    {
        return -1;
    }

    decoder->end_of_file = 0;
    decoder->decoder_drained = 0;
    return 0;
}

double audio_decoder_get_duration(const struct audio_decoder_s* decoder)
{
    return decoder != NULL ? decoder->duration : 0.0;
}

const char* audio_decoder_get_title(const struct audio_decoder_s* decoder)
{
    return decoder != NULL ? decoder->title : "";
}

const char* audio_decoder_get_artist(const struct audio_decoder_s* decoder)
{
    return decoder != NULL ? decoder->artist : "";
}

const char* audio_decoder_get_album(const struct audio_decoder_s* decoder)
{
    return decoder != NULL ? decoder->album : "";
}

int audio_decoder_get_format(const struct audio_decoder_s* decoder,
                             int* out_bit_rate, int* out_sample_rate,
                             int* out_channels, const char** out_codec)
{
    if (decoder == NULL || decoder->format_context == NULL ||
        decoder->stream == NULL || decoder->codec_context == NULL)
    {
        return 0;
    }
    AVCodecParameters* par = decoder->stream->codecpar;
    if (out_bit_rate != NULL)
    {
        *out_bit_rate = (par != NULL && par->bit_rate > 0) ? (int)par->bit_rate : 0;
    }
    if (out_sample_rate != NULL)
    {
        *out_sample_rate = decoder->codec_context->sample_rate;
    }
    if (out_channels != NULL)
    {
        *out_channels = decoder->codec_context->ch_layout.nb_channels;
    }
    if (out_codec != NULL)
    {
        *out_codec = (decoder->codec_context->codec != NULL)
                         ? decoder->codec_context->codec->name
                         : "?";
    }
    return 1;
}

unsigned char* audio_decoder_load_album_art(const struct audio_decoder_s* decoder,
                                            int* out_w, int* out_h)
{
    if (decoder == NULL || decoder->album_rgba == NULL)
    {
        return NULL;
    }
    if (out_w != NULL)
    {
        *out_w = decoder->album_w;
    }
    if (out_h != NULL)
    {
        *out_h = decoder->album_h;
    }
    return decoder->album_rgba;   /* 只读借用 */
}

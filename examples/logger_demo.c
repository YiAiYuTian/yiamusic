#include "utils/logger.h"

#include <stdio.h>
#include <string.h>

/*
 * 极简播放器场景 demo：模拟打开音频文件、解码、音频设备初始化的完整错误链路
 * 演示 CHECK_RET / CHECK_PTR / CHECK_FATAL 三套校验宏与 LOG_* 全等级输出
 */

#define FAKE_PCM_BUFFER_SIZE 4096

/* 模拟音频文件句柄 */
struct fake_audio_file_s
{
    const char* path;
    int sample_rate;
    int channels;
    int exists;
};

/* 模拟打开音频文件：空指针 / 文件不存在 / 权限 三类错误路径 */
static err_code_t fake_open_audio_file(const char* path, struct fake_audio_file_s* out_file)
{
    CHECK_PTR(path);
    CHECK_PTR(out_file);
    CHECK_RET(strstr(path, ".wav") != NULL, ERR_CODE_AUDIO_FORMAT_UNSUPPORTED,
              "不支持的格式: %s", path);
    CHECK_RET(strstr(path, "missing") == NULL, ERR_CODE_FILE_NOT_FOUND,
              "文件不存在: %s", path);
    CHECK_RET(strstr(path, "readonly") == NULL, ERR_CODE_PERMISSION_DENIED,
              "无读取权限: %s", path);

    out_file->path = path;
    out_file->sample_rate = 48000;
    out_file->channels = 2;
    out_file->exists = 1;

    LOG_DEBUG("文件头解析完成: %d Hz x %d ch", out_file->sample_rate, out_file->channels);
    return ERR_CODE_OK;
}

/* 模拟解码一帧：缓冲区校验 + 流结束 */
static err_code_t fake_decode_frame(const struct fake_audio_file_s* file, short* buffer, int buffer_size)
{
    CHECK_PTR(file);
    CHECK_PTR(buffer);
    CHECK_RET(file->exists == 1, ERR_CODE_FILE_NOT_FOUND, "句柄已失效");
    CHECK_RET(buffer_size >= FAKE_PCM_BUFFER_SIZE, ERR_CODE_BUFFER_OVERFLOW,
              "缓冲区不足: %d < %d", buffer_size, FAKE_PCM_BUFFER_SIZE);

    /* 模拟已全部解码完成 */
    static int g_frames_decoded = 0;
    if (g_frames_decoded >= 2)
    {
        LOG_INFO("音频流结束，共解码 %d 帧", g_frames_decoded);
        return ERR_CODE_AUDIO_STREAM_END;
    }

    memset(buffer, 0, (size_t)buffer_size);
    g_frames_decoded++;
    LOG_TRACE("解码帧 %d: %s", g_frames_decoded, file->path);
    return ERR_CODE_OK;
}

/* 模拟音频设备初始化：设备号非法即失败 */
static err_code_t fake_init_audio_device(int device_id)
{
    CHECK_RET(device_id >= 0, ERR_CODE_INVALID_PARAM, "非法设备号: %d", device_id);
    CHECK_RET(device_id != 99, ERR_CODE_AUDIO_DEVICE_INIT, "设备 %d 初始化失败", device_id);

    LOG_INFO("音频设备 %d 已就绪 (48kHz float32 立体声)", device_id);
    return ERR_CODE_OK;
}

/* 模拟解码器上下文创建：致命内存失败路径（实际不触发） */
static err_code_t fake_create_decoder(const struct fake_audio_file_s* file, void** out_decoder)
{
    CHECK_PTR(file);
    static int decoder_context = 0;
    *out_decoder = &decoder_context;
    CHECK_FATAL(*out_decoder != NULL, "解码器上下文创建失败，无法继续运行");
    LOG_DEBUG("解码器上下文就绪");
    return ERR_CODE_OK;
}

int main(void)
{
    short pcm_buffer[FAKE_PCM_BUFFER_SIZE];
    struct fake_audio_file_s audio_file;
    void* decoder = NULL;
    err_code_t code;

    logger_set_level(LOGGER_LEVEL_TRACE);
    LOG_INFO("=== 播放器错误码 / 日志系统 demo 开始 ===");

    /* 1. 正常路径：打开 + 解码器 + 设备 */
    code = fake_open_audio_file("music/-demo_song.wav", &audio_file);
    LOG_INFO("打开音频: %s", err_code_get_str(code));

    code = fake_create_decoder(&audio_file, &decoder);
    LOG_INFO("创建解码器: %s", err_code_get_str(code));

    code = fake_init_audio_device(0);
    LOG_INFO("初始化设备: %s", err_code_get_str(code));

    /* 2. 解码到流结束 */
    for (int i = 0; i < 4; i++)
    {
        code = fake_decode_frame(&audio_file, pcm_buffer, FAKE_PCM_BUFFER_SIZE);
        if (code == ERR_CODE_AUDIO_STREAM_END)
        {
            break;
        }
        LOG_DEBUG("第 %d 次解码返回: %s", i + 1, err_code_get_str(code));
    }

    /* 3. 错误路径合集：每一行演示一种错误码 */
    LOG_WARN("--- 以下为错误路径演示 ---");

    code = fake_open_audio_file(NULL, &audio_file);
    LOG_ERROR("空指针路径: %s", err_code_get_str(code));

    code = fake_open_audio_file("music/demo_song.flac", &audio_file);
    LOG_ERROR("格式错误路径: %s", err_code_get_str(code));

    code = fake_open_audio_file("music/missing_demo_song.wav", &audio_file);
    LOG_ERROR("文件缺失路径: %s", err_code_get_str(code));

    code = fake_open_audio_file("music/readonly_demo_song.wav", &audio_file);
    LOG_ERROR("权限路径: %s", err_code_get_str(code));

    code = fake_init_audio_device(99);
    LOG_ERROR("设备失败路径: %s", err_code_get_str(code));

    code = fake_init_audio_device(-1);
    LOG_ERROR("参数非法路径: %s", err_code_get_str(code));

    code = fake_decode_frame(&audio_file, pcm_buffer, 16);
    LOG_ERROR("缓冲区溢出路径: %s", err_code_get_str(code));

    LOG_INFO("=== demo 结束（FATAL 路径会 abort，此处不触发） ===");
    return 0;
}

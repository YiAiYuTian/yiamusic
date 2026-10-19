#ifndef YIA_PLUGINS_H
#define YIA_PLUGINS_H

#include <SDL3/SDL.h>
#include "yia_plugin.h"

/*
 * 插件系统宿主侧：
 * - 启动时扫描 exe 同目录 plugins/*.dll
 * - 每个DLL必须导出 yia_plugin_query；缺符号/版本不符/创建失败/回调崩溃
 *   均只禁用该 DLL 并写日志，宿主与其他插件不受影响
 * - 事件 / 键盘拦截 / 每帧自绘 三类回调，见 sdk/yia_plugin.h
 */

struct app_context_s;

int plugins_init(struct app_context_s* app);
void plugins_shutdown(struct app_context_s* app);

/* 通用事件广播（data 指向类型见 yia_plugin.h） */
void plugins_notify(struct app_context_s* app, int event, const void* data);

/* on_metadata 回调广播（data = const yia_track_info_t*；切歌 / 无缝接歌后调用） */
void plugins_notify_metadata(struct app_context_s* app, const yia_track_info_t* info);

/* on_spectrum 回调广播（v3：每帧频谱；bars/peaks 零拷贝，仅本次回调有效） */
void plugins_notify_spectrum(struct app_context_s* app, const float* bars, int bar_count,
                             const float* peaks, float energy);

/* 键盘：返回 1 表示被某插件拦截，宿主不再处理 */
int plugins_handle_key(struct app_context_s* app, int key, int scancode, int mod, int repeat);

/* 是否有已加载的插件（快速短路事件组装开销） */
int plugins_loaded(void);

/* 每帧自绘（须在渲染帧内、宿主 UI 之后调用） */
void plugins_frame(struct app_context_s* app, double time_seconds);

/* 背景绘制（须在渲染帧内、clear 之后、频谱/UI 之前调用） */
void plugins_background(struct app_context_s* app, double time_seconds);

#endif /* YIA_PLUGINS_H */

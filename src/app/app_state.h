#ifndef YIA_APP_STATE_H
#define YIA_APP_STATE_H

/*
 * 会话状态持久化（从 app.c 拆出）：
 * - yiamusic.settings：主题/语言/音量/循环/视觉/桌面歌词/窗口位置尺寸
 * - yiamusic.state：上次曲目索引 + 播放位置
 * 只负责读写与合并，不参与播放逻辑。
 */

struct app_context_s;

/* 启动时读取 yiamusic.settings 并合并进 config（ini 显式键优先） */
void app_state_load_settings(struct app_context_s* app);

/* 退出时保存 yiamusic.settings（窗口位置/尺寸仅在非全屏/最大化时记录） */
void app_state_save_settings(const struct app_context_s* app);

/* 退出时保存 yiamusic.state（曲目索引 + 播放位置） */
void app_state_save_playback(const struct app_context_s* app);

/* 启动时恢复上次播放；成功返回 1（仅在没有命令行指定音乐时调用） */
int app_state_restore_playback(struct app_context_s* app);

#endif /* YIA_APP_STATE_H */

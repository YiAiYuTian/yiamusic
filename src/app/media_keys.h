#ifndef YIA_MEDIA_KEYS_H
#define YIA_MEDIA_KEYS_H

/*
 * 全局媒体键：Windows 用 RegisterHotKey + 消息钩子；Linux 用 MPRIS（D-Bus）。
 * 钩子/回调只把键位记到队列，真正的切歌/暂停在主循环 media_keys_poll() 后处理——
 * 避免在系统回调里直接操作播放器（历史黑屏/卡死的根因）。
 */

enum
{
    MEDIA_KEY_NONE = 0,
    MEDIA_KEY_PLAY_PAUSE = 1,
    MEDIA_KEY_NEXT = 2,
    MEDIA_KEY_PREV = 3,
    MEDIA_KEY_STOP = 4
};

/* 安装消息钩子/注册 MPRIS；返回成功初始化的数量（0..4） */
int media_keys_init(void);

/* 注销媒体键/释放 D-Bus 连接 */
void media_keys_shutdown(void);

/* 取走并清除待处理媒体键（主循环每帧调用一次） */
int media_keys_poll(void);

/* 同步播放状态，供 MPRIS PlaybackStatus 使用（Windows 无操作） */
void media_keys_set_playing(int playing);

#endif /* YIA_MEDIA_KEYS_H */

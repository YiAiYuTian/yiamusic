#ifndef YIA_APP_H
#define YIA_APP_H

#include <SDL3/SDL.h>
#include "audio/audio_player.h"
#include "audio/audio_fft.h"
#include "config/config.h"
#include "yia_plugin.h"

/*
 * 顶层应用上下文：模块编排、播放状态、歌曲列表、事件处理。
 * 具体模块（渲染 / 解码 / 文字）对 app.h 只以不透明指针形式出现。
 */

#define YIA_APP_TEXT_MAX 256


struct render_context;
struct text_context;
struct desktop_lyrics;
struct lyrics;
struct track_load_job;
struct audio_eq;

struct app_context
{
    struct app_config config;

    SDL_Window* window;
    struct render_context* renderer;
    struct text_context* text;
    struct desktop_lyrics* desktop_lyrics;
    struct audio_player* player;
    struct audio_fft* fft;
    struct lyrics* lyrics;       /* 当前曲目的 .lrc 歌词，无则 NULL */

    /* 歌曲列表 */
    char** playlist;
    int playlist_count;
    int current_index;

    /* CUE 分轨元数据（与 playlist 并行；非 CUE 轨 offset=0/duration=0/title=NULL） */
    double* cue_offsets;
    double* cue_durations;
    char** cue_titles;
    int cue_meta_capacity;

    /* 播放列表显示名缓存（utils_basename_no_ext 结果，随列表增长同步） */
    char** playlist_names;
    int playlist_names_count;
    int playlist_names_capacity;

    /* 下一首预载（切歌异步化：后台线程打开解码器，主线程接管） */
    struct track_load_job* pending_load;
    int next_preload_index;         /* 预载对应的列表序号；-1 = 无预载（随机/单曲/末尾） */

    /* 均衡器（所有权在 app；指针借给播放器在解码线程使用） */
    struct audio_eq* eq;

    /* 拖放批次（DROP_BEGIN 与 DROP_COMPLETE 之间） */
    int drop_active;
    int drop_base_count;         /* 批次开始时的曲目数量 */

    /* 当前曲目信息 */
    char title[YIA_APP_TEXT_MAX];
    char artist[YIA_APP_TEXT_MAX];
    char album[YIA_APP_TEXT_MAX];

    /* 文件对话框回调结果投递（回调在 SDL 内部线程触发，这里转主线程处理） */
    char** pending_paths;
    int pending_path_count;
    SDL_Mutex* pending_mutex;

    double cached_position;      /* 本帧播放位置快照（每帧只读一次音频流） */
    double cached_duration;      /* 当前曲目时长缓存（-1=未知；切歌时刷新，避免每帧等解码锁） */
    int frame_skip_streak;       /* 连续渲染跳帧计数（swapchain/GPU 挂起看门狗） */

    /* 引擎输入快照（事件层写入，插件经宿主 API 读取） */
    float mouse_x;
    float mouse_y;
    int mouse_inside;
    int mouse_left;
    int mouse_left_prev;
    int mouse_pressed;
    int mouse_released;
    float mouse_wheel_accum;     /* 自插件上次取走以来的累计滚轮 */

    /* 插件纹理登记表（create_texture 登记、destroy_texture 移除；退出时兜底释放） */
    struct live_texture
    {
        SDL_GPUTexture* tex;
        struct live_texture* next;
    } *live_textures;
    int mouse_over_plugin;       /* 插件组件悬停（屏蔽窗口拖拽/内置交互） */
    int mouse_right;             /* 右键按住（事件层维护） */
    int mouse_right_prev;
    int mouse_right_pressed;     /* 本帧按下沿 */
    int text_input_active;       /* 文本输入模式（插件 start/stop） */
    long long text_input_focused_id;  /* 当前聚焦的文本输入框 id（-1 = 无） */
    char* text_input_buf_ptr;    /* 聚焦插件的 buf 指针（事件层直接写入；无聚焦 = NULL） */
    int text_input_buf_cap;      /* 对应缓冲容量 */

    /* 插件频谱视觉风格注册表（V 键循环扩展到 4+count） */
    struct plugin_style_entry
    {
        char name[48];
    } plugin_styles[16];
    int plugin_style_count;

    /* 播放历史（最近 YIA_PLAY_HISTORY_MAX 首；环形写指针） */
    struct play_history_entry
    {
        char* path;              /* yia_strdup；app_destroy 释放 */
        double played_at;        /* 单调秒 */
    } history[24];
    int history_count;
    int history_cursor;

    int progress_dragging;       /* 界面插件正在拖进度条（门控自动连播） */
    uint64_t plugin_active_id;
    double last_activity;        /* 最近一次输入时间（单调秒） */

    /* 临时提示（宿主缓存，界面插件经 get_toast 读取并渲染） */
    char toast_text[256];
    double toast_expire;         /* 单调秒；0 = 无 */
    double toast_total;          /* 总时长（秒） */

    /* 插件热键注册表（命中广播 YIA_EVENT_HOTKEY） */
    struct hotkey_entry
    {
        int key;                 /* SDL_Keycode */
        int mod;                 /* SDL_Keymod（0 = 无修饰） */
        int cmd_id;
    } hotkeys[8];
    int hotkey_count;

    /* A-B 循环：A 设起点、B 设终点（再按任一键清除）；切歌自动清除 */
    double ab_start;
    double ab_end;
    int ab_active;

    /* 睡眠定时：T 键 15/30/60 分钟轮换；到期自动暂停 */
    double sleep_deadline;       /* 单调秒；0 = 关闭 */
    int sleep_minutes;

    /* 收藏曲目（路径列表，持久化 yiamusic.favorites） */
    char** favorites;
    int favorites_count;

    /* 歌词偏移（秒，正值歌词提前；[ / ] 键调整） */
    double lyrics_offset;

    /* 当前曲目封面纹理（每曲创建，随宿主渲染核心管理） */
    void* album_texture;
    int album_texture_w;
    int album_texture_h;
    void* album_texture_pending_destroy;
    unsigned char* album_pending_rgba;
    int album_pending_w;
    int album_pending_h;

    float volume;
    float volume_before_mute;    /* 静音前的音量（-1 表示无记录） */
    int quit;
};

struct app_context* app_create(void);
void app_destroy(struct app_context* app);

/* 初始化 SDL / 窗口 / 各模块，加载歌曲列表；成功返回 0 */
int app_initialize(struct app_context* app, int argc, char** argv);
void app_run(struct app_context* app);

/* ---- 供 ui / 事件处理调用的行为接口 ---- */

void app_load_track(struct app_context* app, int index, int autoplay);
void app_remove_track(struct app_context* app, int index);
void app_add_paths(struct app_context* app, const char* const* paths, int count, int autoplay_first);
void app_next_track(struct app_context* app, int auto_advance);
void app_prev_track(struct app_context* app);
void app_show_toast(struct app_context* app, const char* fmt, ...);
void app_notify_activity(struct app_context* app);
void app_toggle_pause(struct app_context* app);
void app_toggle_ab(struct app_context* app);
void app_set_ab_end(struct app_context* app);
void app_cycle_sleep(struct app_context* app);
void app_queue_remove(struct app_context* app, int index);
void app_queue_move(struct app_context* app, int from, int to);
void app_queue_shuffle(struct app_context* app);
void app_queue_sort_by_path(struct app_context* app);
void app_register_dsp(struct app_context* app, yia_dsp_fn fn, void* userdata);

/* EQ 预设持久化（exe 目录 eq_presets.cfg）：save/load 返回 1 成功；count/name 枚举 */
int app_eq_preset_save(struct app_context* app, const char* name);
int app_eq_preset_load(struct app_context* app, const char* name);
int app_eq_preset_count(struct app_context* app);
const char* app_eq_preset_name(struct app_context* app, int index);

int app_is_favorite(const struct app_context* app, int index);
void app_toggle_favorite(struct app_context* app);
void app_toggle_favorite_index(struct app_context* app, int index);
void app_cycle_lyrics_offset(struct app_context* app, int direction);
void app_seek_to(struct app_context* app, double seconds);
void app_cycle_loop_mode(struct app_context* app);
void app_cycle_speed(struct app_context* app, int direction);
void app_cycle_visual_style(struct app_context* app);
void app_cycle_theme(struct app_context* app);

/* 桌面歌词开关（U）：按需创建独立置顶窗口，并同步 config.desktop_lyrics */
void app_toggle_desktop_lyrics(struct app_context* app);
/* 指定主题（0..theme_count-1）：同步 config、背景与内置 UI（SDK v12 / 插件调用） */
void app_set_theme(struct app_context* app, int index);
void app_toggle_desktop_lyrics(struct app_context* app);
void app_adjust_volume(struct app_context* app, float delta);
void app_toggle_mute(struct app_context* app);
void app_open_file_dialog(struct app_context* app);
void app_open_folder_dialog(struct app_context* app);

/* 键盘事件处理，返回 1 表示按键已消费（mod 来自事件本身） */
int app_handle_key(struct app_context* app, SDL_Keycode key, SDL_Scancode scancode, SDL_Keymod mod);

#endif /* YIA_APP_H */


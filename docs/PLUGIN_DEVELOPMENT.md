# yiamusic 插件开发文档

面向插件开发者的完整指南。SDK 头文件：[`sdk/yia_plugin.h`](../sdk/yia_plugin.h) 与可选 UI 节点库 [`sdk/yia_ui.h`](../sdk/yia_ui.h)，
完整可编译示例：[`examples/hello_plugin.c`](../examples/hello_plugin.c) 与
[`src/plugins/builtin_ui.c`](../src/plugins/builtin_ui.c)（内置界面本身就是插件）。

## 1. 快速开始

一个插件 = 一个动态库（DLL/SO），只需导出一个函数：

```c
#include "yia_plugin.h"   // 零依赖，单头文件

static void* create(const yia_host_api_t* api, void* host, uint32_t host_api_size)
{
    /* api = 宿主函数表（保存下来用）；host = 宿主句柄（所有 api 函数的首参） */
    return (void*)1;      /* 返回实例指针（ userdata），NULL = 放弃加载 */
}

YIA_PLUGIN_EXPORT const yia_plugin_desc_t* yia_plugin_query(uint32_t host_api_version)
{
    static yia_plugin_desc_t desc;
    /* 版本协商：宿主会从自身版本向下逐级询问。
       插件可以严格只认自己编译时的版本（不认就返回 NULL），宿主会回退到该版本；
       新插件也可以接受 host_api_version >= 自己需要的版本，一次命中。 */
    if (host_api_version < YIA_PLUGIN_API_VERSION)
    {
        return NULL;
    }
    desc.api_version = YIA_PLUGIN_API_VERSION;
    desc.name = "my_plugin";                     /* 插件名（日志/错误报告用） */
    desc.priority = 100;                         /* 越小越先加载/先收回调 */
    desc.create = create;
    desc.cbs.on_event = ...;
    desc.cbs.on_key = ...;
    desc.cbs.on_draw = ...;
    return &desc;
}
```

编译成任意名字的 DLL 放进 exe 同目录的 `plugins/` 即可。

## 2. 加载规则与容错

- 宿主启动时扫描 `plugins/*.dll`，逐个校验：缺 `yia_plugin_query`、版本不兼容、
  `create` 返回 NULL、回调中崩溃（SEH 隔离）——**只禁用该 DLL 并写日志**，不影响其他插件
- **版本协商**：宿主按自身版本向下逐级调用 `query(v)`；旧插件返回 NULL 的版本会被跳过，
  直到某版返回 `desc.api_version == v` 即按该版前缀加载（宿主函数表只允许尾部追加字段）
- `plugins/plugins.list`（可选白名单）：每行一个 DLL 文件名、`#` 注释；
  存在时仅加载列出的插件
- ini `plugins = 0`：完全关闭插件系统
- ini `builtin_ui = 0`：跳过内置界面插件（builtin_ui.dll），
  界面完全由第三方插件的 `on_draw` 接管（引擎照常运行）

## 3. 回调

| 回调 | 时机 | 备注 |
| --- | --- | --- |
| `on_event` | 生命周期/切歌/seek/音量/拖放/歌词行 | data 指向类型见头文件注释 |
| `on_metadata` | 曲目元数据就绪（切歌/无缝接歌后） | v2 |
| `on_key` | 每个按键 | 返回 1 = 拦截（宿主与后续插件不再处理） |
| `on_spectrum` | 每帧频谱 | 幅值/峰值/能量副本 |
| `on_draw` | 每帧（宿主 UI 之后） | **唯一允许调绘制类函数的地方** |

约定：回调运行在宿主主线程，必须尽快返回；宿主返回的字符串仅在本次回调内有效。

`on_event` 的事件枚举（`data` 指向见头文件注释，部分可空）：

| 事件 | 值 | 触发时机 |
| --- | --- | --- |
| `YIA_EVENT_STARTUP` / `SHUTDOWN` | 0/1 | 插件加载后 / 宿主退出 |
| `YIA_EVENT_TRACK_START` / `TRACK_END` | 2/3 | 曲目开始（含无缝接歌）/ 结束 |
| `YIA_EVENT_SEEK` / `VOLUME_CHANGED` | 4/5 | 拖动进度 / 音量变化 |
| `YIA_EVENT_DROP_PATHS` / `LYRICS_LINE` | 6/7 | 拖放文件 / 歌词行切换 |
| `YIA_EVENT_QUEUE_CHANGED` | 14 | 队列增删/打乱/移动后 |
| `YIA_EVENT_FAVORITE_CHANGED`（v7） | 10 | 收藏或取消收藏 |
| `YIA_EVENT_EQ_CHANGED`（v7） | 11 | EQ 增益/预设应用 |
| `YIA_EVENT_SPEED_CHANGED`（v7） | 12 | 倍速变化（data = const float*） |
| `YIA_EVENT_CONFIG_RELOAD`（v7） | 13 | 配置重载完成 |
| `YIA_EVENT_HOTKEY`（v7） | 15 | 插件注册的热键命中（data = const int* cmd_id） |

## 4. 宿主 API（yia_host_api_t 函数表）

所有函数首参为 `create` 收到的 host 句柄。

| 分类 | 函数 |
| --- | --- |
| 播放控制 | `play/pause/toggle_pause/next_track/prev_track/seek`、`get_position/get_duration/get_state`、`get/set_volume`、`get/set_speed`、`get/set_loop_mode` |
| 播放列表 | `get_track_count/get_current_index/get_track_path/load_track/add_paths`、`remove_track`（删除曲目，删当前曲自动停止并复位，自动落盘 m3u8） |
| 元数据/歌词 | `get_track_info`、`get_lyrics_line_count/time/text/find_lyrics_line` |
| 频谱数据 | `get_spectrum_bars/bar_count/energy`、`get_waveform` |
| 配置（只读） | `get_config_int/float/string` —— 按 yiamusic.ini 键名 |
| 绘制 | `draw_quad/rounded_rect/circle/triangle/colored_triangle/gradient_quad/ring_arc/rect_outline`、`draw_text/draw_text_aligned/draw_text_ellipsized/draw_text_dynamic/draw_text_ellipsized_dynamic/measure_text`、`get_window_size` |
| 反馈 | `toast`（宿主缓存，界面插件渲染）、`log`（写宿主日志） |
| 输入快照 | `get_mouse_state/get_mouse_left/pressed/released/wheel`、`mark_plugin_ui_hover`、`set_progress_dragging` |
| A-B/睡眠/视觉 | `get_ab_active/ab_start/ab_end`、`get_sleep_minutes/deadline`、`get/set_visual_style`、`get_last_activity`、`format_time` |
| 收藏/歌词偏移 | `is_favorite/toggle_favorite`、`get/set_lyrics_offset` |
| UI 组件 | `ui_button/ui_checkbox/ui_slider/ui_progress_bar/ui_badge`（立即模式） |
| 行布局缓存（v4） | `line_layout_create/destroy/draw/width`：布局一次、动画仅 scale 变换、零重排 |
| 封面图（SDK v5） | `has_album_art/draw_album_art`（右上角专辑封面，RGBA 纹理由宿主缓存） |
| 均衡器（v3） | `get_eq_band_count/get_eq_gain/set_eq_gain`（10 段，-12~+12 dB，无瞬态） |
| 环境/状态（v5） | `is_fullscreen/get_runtime_dir`（exe 目录，尾部带分隔符） |
| 输入扩展（v6） | `get_mouse_right/get_mouse_right_pressed`（右键状态，配合 `ui_menu`） |
| 队列操作（v6） | `queue_move/queue_remove/queue_shuffle`（移动/移除/打乱，触发 `YIA_EVENT_QUEUE_CHANGED`，自动落盘 m3u8） |
| DSP（v6） | `register_dsp`（解码线程回调，EQ 之后、入环形队列之前） |
| 菜单/输入框（v6） | `ui_menu/ui_text_input`（立即模式右键菜单、文本输入框） |
| 封面高级绘制（v6） | `draw_album_art_ex`（mode 0=拉伸 1=等比裁剪 2=圆角） |
| 视觉风格注册（v7） | `register_visual_style/get_visual_style_count/get_visual_style_name`（进 V 键循环） |
| 播放历史（v7） | `get_play_history`（最近 max 条，最近在前；同曲相邻只刷新时间） |
| 音频格式（v7） | `get_audio_format`（码率/采样率/声道/codec 短名） |
| EQ 预设（v7） | `eq_save_preset/eq_load_preset/eq_preset_count/eq_preset_name`（exe 目录 eq_presets.cfg） |
| 热键（v7） | `register_hotkey`（SDL_Keycode + SDL_Keymod；命中广播 `YIA_EVENT_HOTKEY`） |
| 插件纹理（v8） | `create_texture/destroy_texture/draw_texture`（RGBA 像素建 GPU 纹理，绘制任意四边形；同纹理连续绘制自动合并批次） |
| 插件 Shader（v9） | `create_plugin_shader/destroy_plugin_shader/draw_plugin_shader`（内置顶点 + 插件片元 HLSL，YIA_UB 统一缓冲） |
| 网络流媒体（v10） | `open_url(url)`（http/https 直播流；进度条显示 LIVE、seek 自动禁用） |
| CUE 分轨（宿主能力） | 拖入 .cue 自动展开多轨（FILE/INDEX 解析、performer - title 命名、轨起始 seek、区间时长；播放列表移动/洗牌/排序时偏移同步） |
| 主题/文案（v11） | `get_theme_color(slot)`（warm/ink/celadon/dusk/plum/paper 14 色槽：0..6 旧槽 + 7..13 BG_TOP/BG_BOTTOM/SCRIM/SHADOW/ACCENT_2/ACCENT_SOFT/FOCUS）+ `get_ui_text(key)`（zh/en 133 键；未知 key 原样返回） |
| 主题控制 / 度量 / 窗口（v12） | `get_theme_count/get_theme_name/get_theme/set_theme`（set 同步背景与内置 UI）；`get_ui_metrics`（safe_top/safe_bottom/进度条/行高/字号，1280×800 基准）；`set_window_size/toggle_fullscreen/minimize_window`；`get_track_info_at`（按索引元数据，路径键惰性缓存）；`get_favorite_count/get_favorite_path`；绘制增强 `draw_rounded_rect_outline/draw_line/draw_text_shadow`；组件 `ui_tabs/ui_slider_vertical/ui_tooltip`；插件数据 `get_plugin_data_dir`（`plugins/data/<name>/` 自动创建）+ 配置 `config_delete/config_has`；文本输入 `begin_text_input/end_text_input/is_text_input_active`；`request_quit`（v13，走正常退出流程）；星空参数 `set_starfield/get_starfield`（v14，实时生效） |

## 4.5 插件纹理上传（SDK v8）

插件可以用 RGBA 像素创建自己的 GPU 纹理（图标、封面、帧动画、渐变遮罩等），
每帧排队绘制，同纹理连续调用自动合并为一次 GPU draw：

```c
/* 创建：RGBA 像素一次性上传（返回句柄；失败 NULL） */
void* tex = api->create_texture(host, 64, 64, rgba_pixels);

/* 每帧绘制（on_draw 内）：位置/尺寸为窗口像素坐标，alpha 0..1 */
api->draw_texture(host, tex, x, y, w, h, 0.9f);

/* 释放（插件退出前；宿主退出时对未释放项兜底清理） */
api->destroy_texture(host, tex);
```

约束：
- `create_texture` 在任意时刻可调用；`draw_texture` 只在 `on_draw` 回调内有效。
- 每帧最多 **64 个四边形**，超出部分本帧丢弃（插件应减少每帧绘制量）。
- 同纹理**连续**调用会合并批次；交替绘制多张纹理会产生多次 GPU draw（仍高效）。
- 纹理句柄是宿主返回的不透明指针，**不要自己 free**；释放一律走 `destroy_texture`。

## 4.6 插件 Shader（SDK v9）

插件可以提交一段**片元 HLSL** 创建自定义 GPU 管线（顶点由宿主内置），在任意矩形区域内
做完全自定义的视觉效果（粒子、波形、渐变遮罩、故障效果等）：

```c
/* 创建：返回管线 id（0..7），失败 -1 */
int id = api->create_plugin_shader(host, my_fragment_hlsl);

/* 每帧绘制（on_draw 内） */
api->draw_plugin_shader(host, id, x, y, w, h);

/* 释放 */
api->destroy_plugin_shader(host, id);
```

**片元入口签名（固定）**：

```hlsl
float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target
```

`uv` 是矩形内归一化坐标（左上 0,0 → 右下 1,1）。

**统一缓冲约定（字段名与顺序勿改，cbuffer YIA_UB : register(b0, space3)）**：

```hlsl
cbuffer YIA_UB : register(b0, space3) {
    float4 u_rect;        /* 绘制矩形 x,y,w,h（像素） */
    float4 u_resolution;  /* 窗口宽、高 */
    float4 u_time_energy; /* 时间秒、频谱能量 0..1、0、0 */
};
```

约束：
- 最多 8 条自定义管线（槽位满返回 -1）。
- 每帧最多 **64 个四边形**；**同一管线连续绘制**自动合并为一次 draw。
- `draw_plugin_shader` 只在 `on_draw` 回调内有效；`create/destroy` 任意时刻可调。
- 宿主退出时对未释放管线兜底清理。

## 4.7 网络流媒体（SDK v10）

插件可以把一个 http(s):// URL 加入播放列表并立即播放（电台、在线直链、Shoutcast/ICY 流）：

```c
api->open_url(host, "https://example.com/live.mp3");
```

约束：
- 直播流时长未知：进度条显示 **LIVE**，拖动 seek 自动禁用（无 duration 不生成进度）。
- 列表里无文件名时显示"网络电台"。
- 本地文件与 URL 可混存于同一播放列表（m3u8 原样保存）。

## 4.8 CUE sheet 分轨（宿主能力）

拖入 `.cue` 文件时宿主自动解析并展开为多个分轨条目：

- 解析 `FILE / TRACK / TITLE / PERFORMER / INDEX 01`（帧率 75）。
- 每轨独立条目：播放时**打开音频文件后立即 seek 到轨起始秒**。
- 时长 = 下一轨偏移 - 本轨偏移（末轨自动用文件实际时长）。
- 显示名优先用 `performer - title`（无 performer 用 title）。
- 队列的移除/移动/洗牌/排序会**同步携带各轨偏移与标题**（不丢失分轨语义）。
- 播放列表保存为 m3u8 时用扩展行 `#YIA-OFFSET:<秒>:<时长>:<标题>` 携带分轨信息，加载后完整恢复。

## 4.10 桌面歌词（宿主内置）

独立透明置顶窗口（Win32 分层窗口 + SDL3_ttf），显示上一行（灰）+ 当前行（白）。

- 快捷键 **U** 开关；`yiamusic.ini` 的 `desktop_lyrics = 1` 启动即显示。
- 250ms 节流、仅歌词行/文本变化时重渲染（UpdateLayeredWindow）；与主渲染管线零耦合。
- 位置固定屏幕右下角；字体复用 `font_path`（回退 msyh.ttc）。

## 4.9 主题与多语言（v11）

- `get_theme_color(slot)`：返回当前主题某颜色槽（静态存储，勿修改）。
  槽位枚举 `YIA_THEME_COLOR_*`：`BG / PANEL / ACCENT / TEXT / DIM / DIVIDER / WARN`。
  宿主按键 **C** 循环主题（warm 暖砂 → ink 水墨 → celadon 青瓷 → dusk 暮山 → plum 梅影 → paper 纸白），`yiamusic.ini` 的 `theme = warm|midnight` 启动生效。
- `get_ui_text(key)`：内置文案表（zh/en，`lang = zh|en` 切换）的文本；**未知 key 原样返回**（插件可安全 fallback）。
- 内置 UI 全部语义色与主要标签已走主题/文案表——插件用同一套 API 即可与内置界面风格一致。


## 4.11 UI 节点与动画（SDK v17）

`sdk/yia_ui.h` 是 header-only 节点库，不增加链接依赖；所有内存走宿主分配器。

```c
#include "yia_plugin.h"
#include "yia_ui.h"

static yia_ui_context_t ui;
static yia_ui_node_t* root;

// create 回调里：
ui.api = api;
ui.host = host;
yia_ui_custom_desc_t root_desc = {0};
root_desc.base.size = sizeof(root_desc);
root_desc.base.version = YIA_UI_DESC_VERSION;
root_desc.base.type = YIA_UI_CUSTOM;
root = yia_ui_create(&ui, &root_desc.base);

yia_ui_panel_desc_t pd = {0};
pd.base.size = sizeof(pd);
pd.base.version = YIA_UI_DESC_VERSION;
pd.base.type = YIA_UI_PANEL;
pd.base.z = 700;
pd.base.x = 400; pd.base.y = 200;
pd.base.w = 480; pd.base.h = 300;
pd.radius = 14.0f;
// pd.color = ...

yia_ui_node_t* panel = yia_ui_create(&ui, &pd.base);
yia_ui_add_child(root, panel);

// 每帧：
yia_ui_update(&ui, root, dt);
yia_ui_draw(&ui, root);
```

- z 越大越靠前，宿主用深度缓冲保证高 z 覆盖低 z；同 z 内保持提交顺序；
- 节点回调里继续使用 `draw_*`，节点自动设置 layer/alpha/offset；
- `yia_ui_animate()` 支持 alpha / offset_x / offset_y / scale，缓动 `LINEAR / OUT_CUBIC / IN_OUT_CUBIC / OUT_BACK`；
- `yia_ui_show()` 提供 fade + 8px 滑入 + 0.96→1 缩放；
- `yia_ui_click()` 从高 z 向下命中；`yia_ui_pointer()` 维护 pressed/focused，只有同一节点按下并抬起才触发 click；button 自动绘制 hover/pressed/disabled 与焦点描边；`yia_ui_set_disabled()` 可禁用。`yia_ui_create()` 按 desc->type 分派到 panel/label/button/image/custom；desc 基类放在派生 desc 第一位，运行期走 vtable。

新 UI 挂到更高 z 即可被已有 UI 正确遮挡，不需要手工判断 `help_open`。开发包 `sample/ui_demo.c` 是可运行的节点/动画/点击示例。截图自动化可用环境变量 `YIA_UI_OPEN=help|settings|eq|favorites|history|lyrics|list` 启动时直接打开对应面板。
## 5. 性能核心：行布局缓存（line_layout_*，v4）

**问题**：逐帧改字号 = 每帧文本重排（UTF-8 解码 + 字形查表 + 测量 + 顶点生成），
动画文字会掉帧——这正是内置歌词早期卡顿的根因。

**方案**（与 QQ 音乐 scaleX/scaleY 一致）：布局一次、动画只做 scale 变换：

```c
/* 行文本或窗口宽度变化时重建（不常发生） */
void* layout = api->line_layout_create(host, text, 26.0f, /*dynamic=*/1,
                                        /*max_width=*/0.0f);
/* 每帧动画：scale = 目标字号 / 布局字号，连续浮点，零重排 */
float scale = target_size / 26.0f;
api->line_layout_draw(host, layout, x, y, scale, color);
float w = api->line_layout_width(host, layout);   /* 布局字号下宽度（居中/对齐用） */
/* 不再需要时销毁（切歌/面板关闭） */
api->line_layout_destroy(host, layout);
```

要点：

- `size_px` 是布局基档字号（建议取动画最大字号），`scale` 连续浮点 → 动画像素级平滑
- `max_width > 0` 时按 ellipsized 截断（布局时一次二分，动画期间不测量）
- `dynamic=1` 字形进可淘汰图集页（滚动歌词等长变文字）；静态文本用 0
- 只在文本内容/窗口宽度变化时重建，动画期间零 TTF 调用

## 6. 封面图接口（SDK v5）

宿主在切歌时自动提取内嵌封面（attached_pic → RGBA，上限 512 等比缩放）并建 GPU 纹理；
插件在 `on_draw` 里直接画：

```c
if (api->has_album_art(host))
{
    float size = 150.0f * scale;   /* 按你的布局取尺寸 */
    api->draw_album_art(host, x, y, size, size, 0.95f);   /* 最后是 alpha 0..1 */
}
```

每帧只能画同一张纹理（宿主每帧最多 4 个四边形）；纹理生命周期归宿主，插件无需释放。

## 7. 插件自己的配置：`插件名.键名` 命名空间

插件可以用 `config_get` / `config_set` 读写**自己的持久化配置**：

```c
/* 读取（第三个参数是默认值；键不存在时返回它） */
const char* show = api->config_get(host, "hello.show_spectrum", "1");
int show_on = show != NULL && show[0] != '0';

/* 写入（立即持久化到 plugins/plugins.cfg） */
api->config_set(host, "hello.show_spectrum", show_on ? "1" : "0");
```

**命名规则**：`config_get/set` 的键名完全由插件自选，惯例是
**`你的插件名.你的键名`**——例如内置示例插件 `hello_plugin`（`desc.name = "hello_plugin"`）
读写 `hello.show_spectrum`，前缀 `hello` 就是它自己起的命名空间。
作用：

- 多插件共存时各自的配置互不冲突（都存在同一个 `plugins/plugins.cfg` 里）
- 建议直接用 `desc.name` 的值作为前缀，保持一致

注意 `plugins.cfg` 由宿主管理读写（key=value 纯文本），
**不要**在插件里手动编辑它；也不要把 DLL 白名单写进去（白名单是 `plugins.list`）。

## 8. 做一个界面插件（接管/增强界面）

核心引擎（yiacore.dll）只提供能力，界面全部由插件绘制：

1. `on_draw` 里用 `draw_*` 系列画自己的界面（坐标=窗口客户区像素，y 向下）
2. 交互用输入快照：`get_mouse_state/get_mouse_left/get_mouse_pressed/get_mouse_released`
   （pressed/released 是本帧边沿，适合立即模式点击/拖拽）
3. 自绘交互区悬停时调用 `mark_plugin_ui_hover()` —— 宿主会因此屏蔽
   窗口拖拽/边缘缩放，避免和你的控件抢鼠标
4. 拖动播放进度条时调用 `set_progress_dragging(1)`（松手后 `set_progress_dragging(0)`）——
   宿主会暂缓"播完自动切歌"，避免拖动中曲目被切走
5. 滚轮用 `get_mouse_wheel`（读取后自动清零，每帧最多读一次）

参考 `src/plugins/builtin_ui.c`：进度线拖拽、列表面板滚动/点击、
歌词滚动动画、频谱视觉切换的完整实现。

## 9. 界面插件注意事项（避免与内置 UI/其他插件冲突）

- **控件只画一份**：builtin_ui 已在左下角提供控制列（换一首/音效/随机/音量/EQ）。
  你的插件若也在同一区域画控件，两份控件每帧互相覆盖就会**闪烁**。
  要加自己的控件时：放在不重叠的位置（如右上、面板内），或直接用
  `builtin_ui = 0` 关掉内置界面后全权接管
- **列表面板是最上层**：宿主绘制顺序为 频谱视觉 → 底部进度栏 → 播放列表面板 →
  歌词（面板打开时隐藏）→ toast。面板打开时不要在面板区域画其他内容
- 与宿主交互的组件（点击切歌、拖进度条）记得调用
  `mark_plugin_ui_hover` 屏蔽窗口拖拽，`set_progress_dragging` 门控自动连播

## 10. 使用宿主的日志与内存（经 api 表，SDK 唯一入口）

插件**只通过 `yia_host_api_t` 函数指针表**使用宿主的日志与内存，不需要也不允许
include 宿主内部头文件（`utils/logger.h`、`utils/memory.h` 不出现在开发包里）：

```c
/* 格式化日志：level 用 YIA_LOG_* 常量；与宿主共享等级配置与输出流（yiamusic.log） */
api->log_ex(host, YIA_LOG_INFO, "已加载，eq_gain=%.1f", api->get_eq_gain(host, 3));
api->log_ex(host, YIA_LOG_WARN, "配置键缺失，使用默认值");
api->log_ex(host, YIA_LOG_ERROR, "line_layout_create 失败");

/* 宿主内存分配器（对齐 16）；free 必须配对。用于跨回调保存的缓冲 */
void* buf = api->alloc(host, size);
api->free(host, buf);
```

- 等级常量：`YIA_LOG_TRACE(0) < YIA_LOG_DEBUG(1) < YIA_LOG_INFO(2) <
  YIA_LOG_WARN(3) < YIA_LOG_ERROR(4) < YIA_LOG_FATAL(5)`（与宿主内部一致）
- 日志行宿主侧标注为 `plugin` 来源；Release 下与宿主共享 `yiamusic.log`
- 插件 CMake 只需 `find_package(yiacore)` + `target_link_libraries(... yia::yiacore)`，
  **不链接宿主导入库、不依赖任何宿主导出符号**（纯 SDK 模型，见 `hello_plugin` 示例）

## 11. 性能最佳实践

- **禁止每帧改字号**：`draw_text`/`draw_text_aligned` 每帧传不同 `size_px` 会导致
  逐帧重排+字形换档栅格化（掉帧根源）。动画文字一律用行布局缓存（见第 5 节）
- **静态文字用静态页**：`dynamic` 参数默认 0 即可；只有"每帧内容都在变"的长文本
  （滚动歌词、跑马灯）才用 `draw_text_dynamic`/`draw_text_ellipsized_dynamic`，
  避免挤占静态字形页导致其他静态文字被淘汰重栅格化
- **测量缓存**：`measure_text` 每次都会做字形查表；同一文本宽度每帧重复测量会浪费
  CPU——在文本内容变化时才测一次（内置 UI 的时间/模式标签即如此）
- **绘制只在 on_draw 内**：绘制类函数在回调外调用无效（宿主帧批次已结束），
  `on_spectrum` 内禁止绘制
- **回调尽快返回**：所有回调都在宿主主线程；阻塞会卡住整个界面

## 12. 错误处理与日志系统实践

### 12.1 宿主侧容错（插件无需关心，但理解有助于排查）

- **SEH 崩溃隔离**：插件回调中崩溃（访问违例等）由宿主 SEH 捕获，**只禁用该 DLL**，
  其余插件与播放继续运行；日志记录 `plugins/xxx.dll crashed` 与错误地址
- **加载校验链**：缺 `yia_plugin_query` / 版本不兼容 / `create` 返回 NULL / 回调崩溃，
  任一失败即禁该插件（见第 2 节）
- **宿主字符串生命周期**：API 返回的字符串指针仅在**本次回调内**有效；
  需要跨回调保存必须 `api->alloc` 拷贝（宿主不帮你持有多帧）

### 12.2 插件侧错误处理（推荐做法）

- **校验每个 API 返回值**：`create` 失败、`line_layout_create` 返回 NULL、
  `config_get` 返回 NULL（键不存在）等都必须显式处理，不能假定成功
- **分配用 `api->alloc` / 释放用 `api->free`**：不要混用 CRT malloc/free 或
  SDL_free（跨 DLL 堆边界）；分配失败立即返回并释放已取得的资源
- **回调内禁止长阻塞与高频日志**：主线程回调里 `api->log_ex` 只在状态变化/错误时打；
  每帧打的日志会刷爆 `yiamusic.log`（宿主对高频告警有每秒限次，插件请自行克制）

### 12.3 日志使用规范

```c
/* 格式化日志全部经 api 表：宿主负责等级过滤与落盘（yiamusic.log） */
api->log_ex(host, YIA_LOG_INFO,  "my_plugin: 已加载, eq_gain=%.1f", api->get_eq_gain(host, 3));
api->log_ex(host, YIA_LOG_WARN,  "my_plugin: 配置键缺失, 使用默认值");
api->log_ex(host, YIA_LOG_ERROR, "my_plugin: line_layout_create 失败");
```

- 等级：`YIA_LOG_TRACE < YIA_LOG_DEBUG < YIA_LOG_INFO < YIA_LOG_WARN <
  YIA_LOG_ERROR < YIA_LOG_FATAL`（低于宿主当前等级的直接丢弃）
- 宿主内部错误码体系 `err_code_t` 是 C 层实现细节；插件用 `api->log_ex` 输出即可
- Release 下宿主自动落盘 `yiamusic.log`，插件日志与宿主共享同一文件

## 13. Roadmap：已规划的功能方向

按优先级排序（宿主侧实现，插件侧配合）。实现后本文档与 README 会同步更新。

| 方向 | 说明 | 宿主改动 |
| --- | --- | --- |
| ~~播放队列操作~~ | ✅ v6 完成：`queue_move/queue_remove/queue_shuffle`（见 14.1） |
| ~~DSP 处理点~~ | ✅ v6 完成：`register_dsp`（见 14.2） |
| ~~视觉风格注册~~ | ✅ v7 完成：`register_visual_style`（见 14.6） |
| ~~事件补全~~ | ✅ v7 完成：收藏/倍速/EQ/配置重载/热键（见事件表） |
| ~~右键菜单 + 文本输入~~ | ✅ v6 完成：`ui_menu`/`ui_text_input`（见 14.3/14.4） |
| **系统媒体键 + 全局快捷键**（高） | 窗口失焦时响应 Windows 媒体键与全局热键（应用级，非插件级） | 注册 `RegisterHotKey`，事件并入主循环 |
| **音频输出设备**（中） | 枚举输出设备并切换（SDL_GetAudioPlaybackDevices + 重建流） | audio_player 扩展 |
| **迷你模式**（中） | 紧凑小窗（封面 + 进度 + 控制），无边框基础已具备 | 新窗口/布局切换 + SDK 状态 |
| **网络流播放**（中） | decoder 支持 http(s) AVIO 打开 URL（`music_dir` 外的新入口） | decoder 流式 AVIO + 重连 |

> 插件侧可立即做的（零宿主改动）：桌面歌词增强（频谱律动/卡拉 OK 逐字）、
> 听歌统计与 scrobble、歌单格式转换、定时任务扩展、快捷键宏——见第 11 节性能约束。

## 14. SDK v6 新功能：队列 / DSP / 菜单 / 输入框

### 14.1 播放队列操作

```c
api->queue_move(host,   /*from=*/5, /*to=*/0);   /* 置顶，current_index 自动修正 */
api->queue_remove(host, 3);                       /* 当前播放曲目不可移除（忽略） */
api->queue_shuffle(host);                         /* Fisher-Yates 打乱 */
```

每次操作后宿主触发 `YIA_EVENT_QUEUE_CHANGED`（data=NULL，用 `get_track_count`/
`get_track_path` 重读）并自动落盘 `yiamusic_playlist.m3u8`；界面上若持有行索引缓存需重建。

### 14.2 DSP 音频处理

```c
static void my_dsp(void* userdata, float* frames, int frame_count)
{
    /* frames = 交织 float 立体声，可原地修改 */
    (void)userdata; (void)frames; (void)frame_count;
}
/* create() 里注册。注意：宿主为【全局单槽】——所有插件共用同一个回调点，
   后注册者覆盖先注册者（不要多个插件同时抢注册 DSP） */
api->register_dsp(host, my_dsp, my_userdata);
```

调用点：解码线程、均衡器之后、PCM 入环形队列之前。**实时约束：禁止阻塞 /
分配内存 / 文件 IO / 弹窗**——只做纯数学变换，否则会卡解码甚至撑爆环形缓冲。

### 14.3 右键菜单（立即模式）

```c
/* 状态放在插件实例里：int menu_open; */
if (api->get_mouse_right_pressed(host) && 点中我的区域)
    menu_open = 1;
if (menu_open)
{
    const char* items[] = { "播放", "收藏", "移出队列" };
    int sel = api->ui_menu(host, /*id=*/1, x, y, items, 3);
    if (sel >= 0) { menu_open = 0; /* 处理 sel */ }
    else if (api->get_mouse_pressed(host)) menu_open = 0;  /* 点外部关闭 */
}
```

菜单打开期间宿主自动屏蔽窗口拖拽与进度条热区；选中返回 0..count-1，
未选中/关闭返回 -1。

### 14.4 文本输入框（立即模式）

```c
/* buf 归插件所有（宿主就地追加/退格删除，UTF-8） */
static char buf[256]; static int focused = 0;
int now_focused = api->ui_text_input(host, /*id=*/2, x, y, w, h,
                                     buf, sizeof(buf), focused);
if (now_focused && !focused) /* 刚获得焦点 */;
focused = now_focused;
/* 按返回值切换边框颜色，提示用户当前输入目标 */
```

focused=1 时宿主开启文本输入模式（SDL_StartTextInput），键盘字符自动追加到
buf、退格自动删除（含 UTF-8 多字节回退）；buf 内容完全归插件所有。

### 14.5 封面图高级绘制

```c
/* mode: 0=拉伸填充 1=保持比例居中裁剪（cover，源区裁出与目标同宽高比的内接矩形）
         2=圆角遮罩（圆角半径 = min(w,h)*8%，shader 内 SDF 抗锯齿） */
api->draw_album_art_ex(host, x, y, w, h, /*mode=*/2);
```

### 14.6 v7：视觉风格 / 播放历史 / 音频格式 / EQ 预设 / 热键

```c
/* 视觉风格：注册后进 V 键循环（id = 内置数量 + 注册序号，≥4） */
int style_id = api->register_visual_style(host, "我的粒子瀑布");
int total = api->get_visual_style_count(host);          /* 插件风格数 */
const char* name = api->get_visual_style_name(host, 0); /* 0..count-1 */

/* 播放历史：最近 max 条（最近在前，path 归宿主、仅本次回调有效） */
yia_play_entry_t history[8];
int n = api->get_play_history(host, history, 8);

/* 音频格式：无曲目返回 0；codec 如 "flac"/"mp3" */
int bit_rate = 0, sample_rate = 0, channels = 0;
const char* codec = NULL;
if (api->get_audio_format(host, &bit_rate, &sample_rate, &channels, &codec)) { /* ... */ }

/* EQ 预设：持久化 exe 目录 eq_presets.cfg（UTF-8，每行 name|g0|..|g9|preamp）
   load 立即应用并广播 YIA_EVENT_EQ_CHANGED；名字禁含 | / 换行 */
api->eq_save_preset(host, "摇滚");           /* 重名覆盖，成功返回 1 */
api->eq_load_preset(host, "摇滚");           /* 成功返回 1 */
int presets = api->eq_preset_count(host);
const char* first = api->eq_preset_name(host, 0);

/* 热键：key 为 SDL_Keycode（ASCII 键直接写字符码，如 'r'；
   扩展键 F1..F12 等需在插件工程 include SDL3/SDL.h 取 SDLK_* 常量），
   mod 为 SDL_Keymod（0 = 无修饰）。命中广播 YIA_EVENT_HOTKEY（data = const int* cmd_id） */
api->register_hotkey(host, 'r', 0, /*cmd_id=*/1);
/* 同 key+mod 重复注册覆盖；表满（8 条）返回 0 */
```

### 14.7 UI 组件的窗口自适应（v6/v7 统一规则）

`ui_button/ui_checkbox/ui_slider/ui_progress_bar/ui_badge/ui_menu/ui_text_input`
的位置与尺寸按 **1280 宽基准**传入（与内置界面相同），宿主用
`scale = clamp(窗口宽/1280, 0.85, 1.8)` 对内部细节（字号、圆角、内边距、
热区、光标）等比缩放——窗口放大后控件与文字比例不变、不拥挤。
`draw_*` 原语与 `draw_text` 系列则始终用真实像素坐标（不做自动缩放）。

## 15. SDK 版本历史

| 版本 | 新增内容 |
| --- | --- |
| v1 | 播放控制/列表/元数据/歌词/频谱/配置/绘制原语/UI 组件/收藏/歌词偏移/输入快照/AB/睡眠 |
| v2 | `on_metadata` 回调、`on_spectrum` 回调、`get_eq_band_count/get_eq_gain/set_eq_gain` |
| v3 | 插件共享配置 `config_get/config_set`（plugins/plugins.cfg 原子落盘） |
| v4 | 行布局缓存 `line_layout_create/destroy/draw`（布局一次、动画仅 scale 变换） |
| v5 | `draw_text_aligned`（任意对齐）、`draw_text_dynamic`、`line_layout_width`、`remove_track`、`is_fullscreen`、`get_runtime_dir`、封面 `has_album_art/draw_album_art` |
| v6 | 队列 `queue_move/queue_remove/queue_shuffle`、DSP `register_dsp`、右键菜单 `ui_menu`、文本输入 `ui_text_input`、封面 `draw_album_art_ex`、右键输入 `get_mouse_right/get_mouse_right_pressed` |
| v7 | 视觉风格 `register_visual_style/get_visual_style_count/get_visual_style_name`、播放历史 `get_play_history`、音频格式 `get_audio_format`、EQ 预设 `eq_save_preset/eq_load_preset/eq_preset_count/eq_preset_name`、热键 `register_hotkey`；事件 10–15（收藏/倍速/EQ/配置重载/热键）；`draw_album_art_ex` mode 0/1/2 均生效（R15 修复顶点 UV 与圆角 SDF）；`ui_text_input` 字符路由修复（字符自动追加进插件 buf） |

兼容性：宿主通过 `yia_plugin_query` 的版本协商挑一个插件能接受的接口版本，再按
`yia_host_api_t.size` 做前缀兼容——旧插件（低版本编译）仍可加载，只是拿不到新增字段。

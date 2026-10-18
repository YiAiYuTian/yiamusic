# yiamusic 开发路线图

> SDK 当前版本：v16（149 个宿主函数、16 事件、API_VERSION 16；v15 桌面歌词样式、v16 任意主题取色）
> 内置界面：builtin_ui.dll（优先级 0，可关闭）；绘制拆分为 ui_theme / ui_layout / ui_draw / ui_panels / ui_settings
> 架构：yiamusic.exe（薄启动器）→ yiacore.dll（引擎）→ plugins/*.dll（界面/功能扩展）

## 交互 / 配色 / 功能 30 轮状态（R1–R26）

| 方向 | 状态 |
|---|---|
| 交互修复 | ✅ Ctrl+F/搜索关闭后 Tab 可再开、过滤/搜索统一收尾；`Ctrl+L` 定位当前；双击空白最大化 |
| 配色 | ✅ 6 套主题（warm 深色 + ink/celadon/dusk/plum/paper 纸感浅色），14 语义色槽；纸白浅色主题含星空自动关闭、背景亮度系数；宿主控件跟随主题；280ms UI+背景过渡 |
| 可读性 | ✅ 116 项 CTest 含每套主题 TEXT≥4.5:1、DIM/ACCENT/ACCENT_2/WARN≥3:1；浅色窗口/迷你按钮改用浅底深图标 |
| 新功能 | ✅ `U` 桌面歌词开关 + 字号/不透明度设置页（SDK v15）、列表多选（X/Shift/Ctrl+A/Del）、命中高亮、最近播放键盘播放、EQ 内置预设 + `P` 切换、主题色板点击/`[ ]` 切换、歌词偏移显示 |
| 自适应 | ✅ 800×500 全量浮层审计；帮助层自动两栏；设置页五页/七行/色板自适应 |
| 质量 | ✅ 每轮 Release + ctest/截图/日志；Release 1.1.0 静音验收 0 ERROR / 0 WARN |

已知留白：桌面歌词位置未持久化（固定右下角）；搜索/过滤输入依赖键盘焦点（自动化仅能验证预置查询）；拖拽排序需真实鼠标（键盘 Ctrl+↑↓ 已可用）。逐轮摘要见 [CHANGELOG](CHANGELOG.md)。

## UI 优先 30 轮状态（R1–R26）

| 方向 | 状态 |
|---|---|
| 浮层 z-order / 重叠 | ✅ 浮层登记表 + 显式互斥；Toast/搜索/信息卡安全槽；`YIA_UI_DEBUG` 矩形调试；安全区居中与遮挡层规则 |
| 视觉 | ✅ 4px 令牌与面板统一、列表/底栏/歌词打磨、DIM 提亮（对比度 2.76→4.80:1）、星空密度/闪烁/流星/星云 |
| 新功能 | ✅ 窗口按钮、迷你模式（F9）、拖拽/Ctrl 排序、列表内过滤（Ctrl+F）、歌词面板（F8）、星空设置页、睡眠/A-B 状态 |
| 拆分 | ✅ ui_draw / ui_panels / ui_settings；builtin_ui 约 3000 行，`ui_panels`/`ui_settings` 各自内聚 |
| 质量 | ✅ 65 项 CTest、800×500 / 1280×800 / 1920×1080 回归、文档截图更新 |

已知留白：桌面歌词缺独立样式/位置面板；搜索与过滤依赖键盘焦点；拖拽排序需真实鼠标（键盘 Ctrl+↑↓ 已可用）。逐轮摘要见 [CHANGELOG](CHANGELOG.md)。

## 第一轮 30 轮状态（M1–M5）

| 里程碑 | 状态 |
|---|---|
| M1 主题 / 去硬编码 | ✅ 14 色槽双主题、133 键文案、内置 UI 零颜色字面量、布局令牌、settings 持久化与 ini 分段 |
| M2 内置 UI 用满 SDK | ✅ 列表收藏/右键菜单/键盘导航/帮助层、信息卡、最近播放、均衡器、设置面板、收藏面板、搜索 |
| M3 SDK | ✅ 版本协商 / 主题·度量·窗口 / 按索引元数据 / 绘制增强 / 组件 / 数据目录·配置 / 文本输入；v13 `request_quit`、v14 `set/get_starfield` |
| M4 引擎功能 | ✅ 封面管线修复 + 圆角/占位、全局媒体键、空状态引导、崩溃 minidump |
| M5 质量 / 拆分 / 发布 | ✅ CTest、模块拆分、日志轮转与单实例、打包脚本 + `-Verify` 验收、README 截图 |


## 第一梯队（价值高，工作量可控）

| # | 方向 | 新增接口 | 状态 |
|---|------|---------|------|
| 1 | **封面图缩放/圆角** | `draw_album_art_ex(x,y,w,h,mode)` — mode 0 拉伸 / 1 保持比例居中裁剪 / 2 圆角遮罩（min(w,h)*8%，shader SDF 抗锯齿） | ✅ v6+v7（mode 1/2 于 v7 生效） |
| 2 | **播放队列操作** | `queue_move(from,to)` / `queue_remove(idx)` / `queue_shuffle()` — 拖拽列表排序、右键移除、随机打乱 | ✅ v6 |
| 3 | **DSP 处理点** | `register_dsp(fn, userdata)` — 解码线程 EQ 后调用（全局单槽，实时约束） | ✅ v6 |
| 4 | **右键菜单组件** | `ui_menu(id, x, y, items[], count)` — 列表行右键弹菜单（收藏/移除/查看信息） | ✅ v6 |
| 5 | **文本输入框** | `ui_text_input(id, x, y, w, buf, buf_size)` — 搜索过滤列表、标签编辑（v7 修复字符路由：字符/退格自动写入插件 buf） | ✅ v6+v7 |

## 第二梯队（有价值，工作量中等）

| # | 方向 | 新增接口 | 状态 |
|---|------|---------|------|
| 1 | **自定义视觉风格注册** | `register_visual_style(name)` → 返回 style_id（≥4），进 V 键循环 | ✅ v7 |
| 2 | **播放历史** | `get_play_history(out[], max)` — 最近 N 首 + 单调秒时间戳（环形 24 条，同曲相邻刷新） | ✅ v7 |
| 3 | **音频信息深度** | `get_audio_format(bit_rate, sample_rate, channels, codec)` — 码率/采样率/声道/codec 短名 | ✅ v7 |
| 4 | **多 EQ 预设管理** | `eq_save_preset(name)` / `eq_load_preset(name)` + `eq_preset_count/name`（eq_presets.cfg 持久化） | ✅ v7 |
| 5 | **热键注册** | `register_hotkey(key, mod, cmd_id)` — 命中广播 `YIA_EVENT_HOTKEY`（8 槽，同键覆盖） | ✅ v7 |
| 6 | **通知事件补全** | `YIA_EVENT_FAVORITE_CHANGED/EQ_CHANGED/SPEED_CHANGED/CONFIG_RELOAD/HOTKEY`（10–15） | ✅ v7 |

## 第三梯队（有趣但工作量大）

| # | 方向 | 说明 |
|---|------|------|
| 1 | **插件纹理上传** | `create_texture(w,h,rgba)` + `draw_texture(x,y,w,h)` + `destroy_texture` — 插件自带图片/帧动画渲染（64 quad/帧批次，同纹连续合并） | ✅ v8 |
| 2 | **插件 Shader** | `create_plugin_shader(fs_hlsl)` + `draw_plugin_shader(id, x,y,w,h)` + `destroy_plugin_shader` — 内置顶点+插件片元，YIA_UB 统一缓冲（时间/能量/矩形），8 槽管线注册表，64 quad/帧按管线合并 | ✅ v9 |
| 3 | **网络流媒体** | `open_url(url)` — HTTP 直播流（ICY/Shoutcast），decoder 网络分支 + 拖放/列表 URL 直入 + LIVE 状态显示 | ✅ v10 |
| 4 | **CUE sheet** | 拖入 .cue 自动展开多轨（FILE+INDEX 解析，performer-title 命名，区间时长，轨起始 seek，m3u8 携带偏移） | ✅ |
| 5 | **多语言/主题系统** | 宿主主题表（warm/midnight，14 色槽）+ 文案表（zh/en，133 键）；SDK get_theme_color/get_ui_text；C 键循环主题、ini 键 theme/lang | ✅ |
| 6 | **桌面歌词** | 独立透明置顶窗口（Win32 分层窗口 + SDL3_ttf，右上角固定；250ms 节流、行变化才重绘）；U 键开关、ini 键 desktop_lyrics | ✅ |

## 已完成

- ✅ 第三梯队 #1：插件纹理上传（create_texture / destroy_texture / draw_texture，多纹理批次 + 宿主登记表兜底释放）
- ✅ 第三梯队 #2：插件 Shader（create_plugin_shader / destroy_plugin_shader / draw_plugin_shader；内置顶点着色器 + 插件片元 HLSL + YIA_UB 统一缓冲 + 8 槽注册表 + 同管线批次合并）
- ✅ 第三梯队 #3：网络流媒体（open_url；decoder 网络分支 avformat_network_init + FFmpeg 原生协议；utils_is_url/scan_add_path URL 直入播放列表；直播流 LIVE 显示、seek 自动禁用）
- ✅ 第三梯队 #4：CUE sheet（utils_cue_parse 解析 FILE/TRACK/TITLE/PERFORMER/INDEX；并行元数据数组随队列移动/洗牌/排序同步；轨起始 seek + 区间时长；m3u8 用 #YIA-OFFSET 携带偏移与标题）
- ✅ 第三梯队 #5：多语言/主题系统（宿主 theme.c 14 色槽 2 主题 + zh/en 133 键文案表；内置 UI 全部语义色走主题；SDK get_theme_color/get_ui_text；C 键循环、yiamusic.ini theme/lang）
- ✅ 第三梯队 #6：桌面歌词（desktop_lyrics.c：Win32 分层置顶窗口 + SDL3_ttf 双行渲染（上灰下行白），与主渲染管线零耦合；U 键开关、desktop_lyrics=1 启动显示）

- ✅ **系统媒体键（全局热键）**：`RegisterHotKey` 注册播放/暂停、上一首、下一首、停止；`SDL_SetWindowsMessageHook` 只写原子标志，主循环 `media_keys_poll()` 处理（不在消息钩子里切歌）。注意 SDL3 钩子返回 true=继续分发、false=吞消息，写反会吞掉 WM_CLOSE/输入。之前因钩子内直接切歌导致黑屏的 `ffe3a47` 已由该实现替代。

- ✅ 插件架构（薄启动器 + yiacore.dll + SEH 崩溃隔离 + 白名单）
- ✅ 空状态引导：无曲目时居中卡片（拖入/快捷键/支持格式），隐藏频谱与底栏；默认音乐目录缺失时记 INFO 而非 ERROR
- ✅ 均衡器面板（E）：10 段垂直滑块，鼠标拖动 + 键盘（←→ 选段 / ↑↓ ±1dB / R 重置），打开时吞掉 ↑↓ 避免误调音量
- ✅ 设置面板（F3）：外观/播放/音频三页（ui_tabs），←→ 切页、Esc 关闭；展示主题/视觉/缩放、音量/倍速/循环/收藏/历史、格式/采样/声道/码率/时长/EQ 状态
- ✅ SDK 版本协商：宿主从自身版本向下逐级 query，旧插件按前缀兼容加载（v10 夹具实测通过）
- ✅ CTest 单测（52 项）：时间/UTF-8/路径、CUE、ini 分段与显式位、settings 往返与优先级、LRC 解析；同时修复缩进 CUE 解析为 0 轨的 bug
- ✅ 拆分 app_state：会话持久化（settings / playback state）从 app.c 抽出；app.c 3219 → 3090 行
- ✅ 单实例守卫（互斥体 + 按进程名激活已有窗口）与日志轮转（>2MB 转 .1）；移除启动器里一处 last-error 误判的旧守卫（它会让正常启动被当成重复实例直接退出）
- ✅ 一键发布包 `scripts/package_release.ps1`：exe/DLL/plugins/music/README/示例 ini/插件文档/SDK 头/licenses；`-Verify` 解压到干净目录静音启动并检查日志无 ERROR
- ✅ 崩溃诊断：未处理异常写 `yiamusic.dmp` + `yiamusic.crash.txt`；`--crash-test` 实测 exit 0xC0000005、9.3MB dump
- ✅ 收藏面板（F4）：`get_favorite_count/path` 列收藏，↑↓ 选择、Enter 按路径反查索引播放
- ✅ 搜索（/）：程序化文本输入（begin/end_text_input），匹配路径并 ↑↓ 切换 + Enter 播放；顺带修复 `ui_text_input` 两个潜在 bug（buf 指针从未赋值、从未 StartTextInput，真实点击也无法键入）
- ✅ 封面图纹理渲染（draw_album_art + has_album_art）
- ✅ A-B 循环 / 睡眠定时 / 收藏 / 歌词偏移 / 倍速 / 随机播放
- ✅ GBK 元数据/歌词自动转换
- ✅ DSP 音频处理点（解码线程 EQ 后回调）
- ✅ 播放队列操作（move/remove/shuffle/sort）
- ✅ 右键 + 文本输入事件透传
- ✅ 事件补全（16 种，0–15：收藏/倍速/EQ/配置重载/热键）
- ✅ 第二梯队全量（SDK v7：视觉风格注册 / 播放历史 / 音频格式 / EQ 预设 / 热键）
- ✅ draw_album_art_ex：mode 0/1/2 均生效（R15 修复图片管线顶点 UV 绑定与圆角 SDF 反向的 bug；此前只显示一个纯色方块）
- ✅ 背景可定制（builtin_background + on_background 回调）
- ✅ 统一 logger（宿主/插件共享）+ 统一内存层（yia_malloc/free）
- ✅ 行布局缓存（Layout Cache）——歌词滚动零重排
- ✅ 无缝接歌（预载解码器 + gapless_base_frames 回绕）

## 2026-10 M1：主题与去硬编码（已完成）

- 主题色槽 7 → 14（BG_TOP/BG_BOTTOM/SCRIM/SHADOW/ACCENT_2/ACCENT_SOFT/FOCUS）；warm/midnight 完整色板
- 内置 UI：颜色字面量清零（ui_theme 令牌层）；窗口比例/几何集中到 ui_layout；布局安全区（标题固定频谱基线之下）
- 可读性：底栏从基线向下渐隐；歌词衬底 + 非当前行 0.45；标题暗色投影
- 文案表 9 → 133 键，用户可见文案 zh/en；提示/列表头/A-B/睡眠倒计时走 get_ui_text
- 配置：yiamusic.settings 持久化（ini 显式键 > settings > 默认）；ini 支持分段
- 修复：歌词字号/行距 s² 二次缩放；toast 方角描边；主题切换背景不跟随

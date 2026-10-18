# yiamusic

基于 **SDL3 GPU + FFmpeg + SDL3_ttf** 的极简 C 语言音乐播放器。
全程 SDL3 GPU 硬件渲染（D3D12），实时 FFT 频谱可视化，6 套明暗主题，无常驻按钮。

> 1.1.1 发布说明见 [docs/RELEASE_NOTES_1.1.1.md](docs/RELEASE_NOTES_1.1.1.md)。

![tech](https://img.shields.io/badge/C17-MSVC%20%2Futf--8-blue) ![render](https://img.shields.io/badge/Render-SDL3%20GPU%20(D3D12)-purple)

## 功能

- **解码播放**：mp3 / flac / wav / ogg / m4a / aac / opus / wma（FFmpeg 解码 + swresample 重采样为 48kHz float 立体声 PCM）
- **实时频谱**：内置基-2 FFT（Hann 加窗、对数频段归并、峰值保持、上升/衰减平滑），GPU 绘制；条数按窗口宽度自适应（固定 16px 间距，满屏宽），全屏时增多条数而非拉伸
- **四种视觉**：频谱条 / 彗星（圆头线尾、颜色循环）/ 时域波形 / 环形频谱（`V` 循环切换，`1-4` 直达）
- **动态背景**：着色器绘制的三层视差星空（逐星闪烁、随音乐能量增亮）+ 暖色地平线微光 + 暗角
- **歌词显示**：与音频同名放一个 `.lrc` 文件（UTF-8 / UTF-16 均可）即自动显示三行滚动歌词
- **拖放添加**：把音乐文件 / 文件夹从资源管理器拖进窗口即可加入列表（自动去重、过滤不支持的格式）
- **极简 UI**：底部悬浮进度线（鼠标活动时淡入、闲置淡出、拖拽 seek）、临时提示文字（toast）、`Tab` 播放列表面板，无常驻控件
- **元数据**：读取标题 / 艺术家 / 专辑（ID3/Vorbis Comment），缺失时回退文件名，全程 UTF-8
- **文件对话框**：`F` 添加音乐文件（多选）、`O` 添加音乐文件夹
- **播放增强**：倍速播放（音调不变）、随机播放、**A-B 循环**（任意片段复读）、**睡眠定时**（15/30/60 分钟到点暂停）、**收藏曲目**（♥ 标记 + 持久化）、**歌词偏移**（±10 秒微调）、**无缝接歌**（列表循环下曲目首尾无间隙衔接，切换瞬间无咔哒）、**重启恢复上次播放**（曲目 + 进度，`yiamusic.state`）
- **10 段均衡器**：RBJ Audio EQ Cookbook peaking 滤波（31.25Hz~16kHz，Q=1，preamp 整体增益），解码线程写环前就地处理、seek/切歌自动清滤波器状态防瞬态，`yiamusic.ini` 可配置各段增益，插件可微调任意频段（系数变更经播放器互斥锁与解码线程隔离，无瞬态）
- **专辑封面**：解码器自动提取内嵌封面（attached_pic，上限 512 等比缩放），切歌/无缝接歌后同步刷新，右上角显示
- **播放列表持久化**：`S` 把当前列表保存为 exe 同目录 `playlist.m3u8`（#EXTM3U/#EXTINF）；拖入或命令行参数传入 `.m3u8` 即加载（相对路径按清单所在目录解析，兼容盘符/根斜杠）
- **插件 v3**：每帧频谱回调 `on_spectrum`（bars/peaks/energy 零拷贝推送）+ 插件共享配置 `config_get/config_set`（持久化 `plugins/plugins.cfg`，按插件名前缀隔离）
- **无边框窗口**：自实现拖拽（按住任意空白处）/ 八向边缘缩放（光标自动变形）/ 双击或 `F11` 最大化。
  拖动不进入 Win32 模态移动循环（`SC_MOVE`），**拖动与缩放过程中渲染持续进行，动画不冻结**

## 界面预览

| 主界面（暖砂 warm，深色） | 主界面（水墨 ink，浅色） |
|---|---|
| ![warm](docs/images/main.png) | ![ink](docs/images/theme-ink.png) |

### 主题（`C` 键循环 / ini `theme = ...`）

| 暖砂 warm（深色） | 水墨 ink（浅色） | 青瓷 celadon（浅色） |
|---|---|---|
| ![warm](docs/images/main.png) | ![ink](docs/images/theme-ink.png) | ![celadon](docs/images/theme-celadon.png) |

| 暮山 dusk（浅色） | 梅影 plum（浅色） | 纸白 paper（浅色） |
|---|---|---|
| ![dusk](docs/images/theme-dusk.png) | ![plum](docs/images/theme-plum.png) | ![paper](docs/images/theme-paper.png) |

> 除暖砂外，其余五套都是纸感浅色主题（自动关闭星空、背景满亮度、深色文字）；切换时 UI 颜色与背景有 280ms 过渡。
> 旧主题名 `midnight/teal/violet/sakura` 仍可读取，分别映射到 ink/celadon/dusk/plum。

| 播放列表（封面 / 艺术家 / 时长 / ♥） | 设置（F3，外观 / 播放 / 音频） |
|---|---|
| ![playlist](docs/images/playlist.png) | ![settings](docs/images/settings.png) |

| 均衡器（E，10 段） | 搜索（/） |
|---|---|
| ![eq](docs/images/equalizer.png) | ![search](docs/images/search.png) |

逐轮改造摘要与里程碑见 [docs/CHANGELOG.md](docs/CHANGELOG.md)。

## 快捷键

| 按键 | 功能 |
| --- | --- |
| `空格` | 播放 / 暂停 |
| `←` / `→` | 快退 / 快进 5 秒 |
| `Ctrl+←` / `Ctrl+→` | 上一首 / 下一首 |
| `↑` / `↓` | 音量 ±5% |
| `M` | 静音 |
| `L` | 播放模式（不循环 / 列表循环 / 单曲循环 / 随机播放） |
| `,` / `.` | 倍速 -/+（0.75x ~ 2.0x，音调不变） |
| `A` / `B` | A-B 循环：A 设起点、B 设终点（进度线高亮区间，再按清除，切歌自动清除） |
| `T` | 睡眠定时：15 / 30 / 60 分钟轮换，到点自动暂停（进度线右侧显示倒计时） |
| `H` | 收藏 / 取消收藏当前曲目（持久化 `yiamusic.favorites`，标题左侧显示 ♥） |
| `[` / `]` | 歌词偏移 ∓0.5 秒（正值歌词提前，范围 ±10 秒） |
| `V` 或 `1`~`4` | 切换视觉效果 |
| `Tab` | 播放列表面板（滚轮滚动、点击切歌、↑↓ 选择 + Enter 播放、`X` 多选） |
| `Shift+↑↓` | 列表范围选择（配合 Del 批量移除，Esc 取消选择） |
| `Del` | 移除选中的曲目（多选时批量） |
| `/` | 搜索曲目（输入即匹配，↑↓ 切换、Enter 播放、Esc 关闭） |
| `F1` | 快捷键帮助层 |
| `F2` | 最近播放 |
| `F3` | 设置（外观 / 播放 / 音频，←→ 切页） |
| `F4` | 收藏面板（↑↓ 选择、Enter 播放） |
| `F9` | 迷你模式（480×160：封面 / 标题 / 进度；再按还原，Esc 也可还原） |
| `Ctrl+F` | 列表内过滤（输入即筛选，Enter 播放首项，Esc 清除） |
| `Ctrl+L` | 打开列表并定位到正在播放的曲目 |
| `U` | 桌面歌词开关（独立置顶透明窗口，按需创建；F3 第 5 页调字号/不透明度） |
| `F8` | 歌词面板（↑↓ 选择歌词行、Enter 跳到该行、Esc 关闭） |
| `E` | 均衡器（←→ 选段、↑↓ ±1dB、R 重置、P 循环预设） |
| `I` | 音频信息卡（格式/采样率/声道/码率/时长/路径） |
| `F` / `O` | 添加音乐文件 / 文件夹 |
| `F11` | 全屏 / 窗口切换（SDL 无边框全屏，覆盖整个显示器） |
| `S` | 保存播放列表为 `playlist.m3u8`（exe 同目录） |
| 拖动空白处 | 移动窗口（边缘 6px 内为缩放热区） |
| 拖动进度线 | 点击/拖拽 scrub（拖动中播完不会跳下一首，放手后以最终位置接管） |
| 拖入音乐文件 | 加入播放列表（自动过滤重复与不支持的格式） |
| 系统媒体键 | 播放/暂停、上一首、下一首、停止（全局，`RegisterHotKey`） |
| `Esc` | 关闭列表 / 面板 / 退出（无边框窗口没有标题栏按钮） |

## 构建

环境要求：Visual Studio 2026（或 2022，改 preset 中的 generator）、CMake ≥ 3.24、vcpkg（经典模式，已安装 `SDL3`、`SDL3_ttf`、`ffmpeg`（SDL3_ttf 运行时依赖 `freetype` 动态库），triplet `x64-windows`）。

vcpkg 路径默认取 `VCPKG_ROOT` 环境变量，否则使用 `D:/VSproject/ThirdParty/vcpkg/vcpkg`（可在 `CMakePresets.json` 或 `CMakeLists.txt` 中修改）。

```bat
:: 配置（VS 多配置生成器，Debug/Release 共用 build/msvc）
cmake --preset msvc

:: 编译 Release (/MD)
cmake --build --preset msvc-release

:: 编译 Debug (/MDd)
cmake --build --preset msvc-debug
```

产物：`build/msvc/Release/yiamusic.exe`（依赖 DLL 由构建后步骤自动复制）。
**Release 为纯窗口程序**（Windows 子系统，无控制台），运行日志写入 exe 同目录 `yiamusic.log`（UTF-8）；Debug 保留控制台方便调试。
`yiamusic.exe` 是自写薄启动器（main/WinMain 双入口按子系统选择，内部 `LoadLibrary` 加载 `yiacore.dll` 并调用 `yia_core_entry`，不走 SDL_main 包装）。
CMake 不使用 find_package，而是直接把 vcpkg 已安装树中的库定义为 IMPORTED 目标（见 `CMakeLists.txt`）。

### Linux

依赖、打包与平台差异见 [docs/LINUX.md](docs/LINUX.md)，最短路径：

```bash
sudo apt install build-essential cmake ninja-build pkg-config \
    libsdl3-dev libsdl3-ttf-dev libavformat-dev libavcodec-dev \
    libavutil-dev libswresample-dev libswscale-dev libfreetype-dev libdbus-1-dev \
    glslang-tools
cmake --preset linux-gcc && cmake --build --preset linux-gcc
ctest --test-dir build/linux-gcc --output-on-failure
scripts/package_linux.sh linux-gcc 1.1.1   # 只生成运行时 tar.gz
```

Linux 走 pkg-config（SDL3/SDL3_ttf/FFmpeg/freetype），HLSL 在构建期由 `glslangValidator` 生成 SPIR-V；插件加载为 `dlopen` + `plugins/*.so`。

### 测试

纯逻辑模块（时间/UTF-8/路径、CUE、ini 与 settings 优先级、LRC）有 CTest 单测，不依赖窗口和音频设备：

```bat
ctest --test-dir build/msvc -C Release --output-on-failure
```

当前 116 项断言；`tests/test_main.c` 里新增用例即可自动纳入。

### 着色器嵌入

`src/shaders/*.hlsl` 在**构建期**预编译并嵌入 `yiacore`：Windows 用 `tools/shader_compile.c`（d3dcompiler）生成 DXBC，Linux 用 `glslangValidator` 生成 SPIR-V（`build/<preset>/gen/include/shaders_{dxbc,spirv}.h`）。运行时零着色器编译（插件自定义管线除外；Linux 下插件运行时编译需要系统 `glslangValidator`）。发布包无需携带 shader 源目录。修改着色器后重新 configure 即可触发重新预编译：

```bat
cmake --preset msvc && cmake --build --preset msvc-release
```

### 安装（测试包 / 插件开发包双包）

`cmake --install` 可输出两套包（默认前缀可改，例如 `--prefix build/dist`）：

```bat
:: 运行时组件（bin/ + plugins/，不含 docs/sdk）
cmake --install build/msvc --prefix build/dist --config Release --component runtime
:: 插件开发包（plugin-dev/）
cmake --install build/msvc --prefix build/dist --config Release --component dev
```

- `bin/` —— **运行时**：`yiamusic.exe` + `yiacore.dll` + 全部运行时 DLL（SDL3/FFmpeg/freetype 等）+ `plugins/` + `yiamusic.ini` + `LICENSE`，可直接运行。
- `plugin-dev/` —— **插件开发包**：可直接运行的 `bin/yiamusic(.exe)` + `bin/plugins/` + `bin/yiamusic.ini`，`lib/yiacore.lib`/`libyiacore.so`、`include/sdk/yia_plugin.h`、`lib/cmake/yiacore/`，以及 `sample/`（find_package + 构建示例插件 + `run` 目标）。

### 一键发布包（zip）

```bat
powershell -ExecutionPolicy Bypass -File scripts/package_release.ps1 -Verify
```

产出 `dist/yiamusic-<版本>.zip`：exe + 全部运行时 DLL + `plugins/builtin_ui.dll`（不含 hello_plugin 示例）+ `music/` 占位说明 + README/`yiamusic.ini`/`LICENSE` + VS 2026 VC 运行时（vcruntime140/140_1/msvcp140 14.51）+ 第三方 `licenses/`（含组件清单与 Microsoft 运行时说明；不含 sdk/ 与 docs/）。
Windows 上双击 exe 即可启动；构建与打包可双击根目录 `package.bat`（内部调用 `package_release.ps1`，因为 `.ps1` 默认双击只会用编辑器打开）。
`-Verify` 会把 zip 解压到干净目录、写入 `default_volume = 0.0` 静音启动，确认进程存活且日志无 `ERROR` 后退出。

插件开发包统一用 CMake install 组件（不再是单独 zip）：

```bat
:: Windows
cmake --install build/msvc --prefix build/dev --config Release --component dev
```

```bash
# Linux
cmake --install build/linux-gcc --prefix build/dev --component dev
```

安装出的 `plugin-dev/` 自带可运行的 `bin/yiamusic(.exe)`、`plugins/`、SDK/CMake config 和 `sample/`：

```bash
cd plugin-dev/sample
cmake -S . -B build
cmake --build build
cmake --build build --target run   # 启动 yiamusic，sample_plugin 已复制到 bin/plugins
```

运行时包只保留 exe 本体：

```bash
scripts/package_linux.sh linux-gcc 1.1.1   # 只生成 dist/yiamusic-<ver>-linux-<arch>.tar.gz
```

第三方插件工程用法（已端到端验证）：

```cmake
find_package(yiacore CONFIG REQUIRED)          # 指定 yiacore_DIR 指向 plugin-dev/lib/cmake/yiacore
target_link_libraries(my_plugin PRIVATE yia::yiacore)
# 自动获得：include 路径（yia_plugin.h）；日志/内存经 api->log_ex / api->alloc 访问，
# 插件不链接宿主导入库、不依赖任何宿主导出符号（纯 SDK 模型）
```

插件运行时将 `plugin-dev/bin/yiacore.dll` 放到 exe 同目录（或 PATH），插件 DLL 放入 `plugins/`。

首次运行会自动扫描：

1. 命令行参数指定的文件 / 目录
2. `yiamusic.ini` 中的 `music_dir`
3. 可执行文件同目录下的 `music/` 文件夹

也可以直接把文件 / 文件夹拖到 exe 上运行。

## 配置（yiamusic.ini / yiamusic.settings）

与 exe 同目录放置 `yiamusic.ini`（全部可省略，参见 `src/config/config.c` 的默认值）。
ini 支持分段（`[window]`、`[visual]`、`[playback]`、`[audio]`、`[text]`、`[plugins]`、`[files]`），
分段只是排版，解析器按 `键 = 值` 读取，旧版无分段的 ini 继续可用。

运行时状态单独存放：`yiamusic.settings`（退出时自动原子写入，记录主题/语言/音量/循环/视觉/窗口位置尺寸）。
优先级：**ini 里显式写出的键 > settings > 内置默认值**——想让某项固定下来就写进 ini，否则沿用上次关闭时的状态。

```ini
[window]
window_width = 1280
window_height = 800
# window_x = 320                 # 省略则沿用上次位置，不会强制定位
# window_y = 116
vsync = 1

[visual]
theme = warm                     # warm / ink / celadon / dusk / plum / paper（C 键切换；写在这里则固定）
lang = zh                        # zh / en
visual_style = comet             # bars / comet / waveform / circular（mirror 为 comet 旧别名）
fft_size = 2048                  # 2 的幂，512~8192
spectrum_bars = 72               # 初始条数；运行时按窗口宽度自适应（约 16px/条，32~160）
spectrum_sensitivity = 1.0       # 灵敏度 0.2~4.0
spectrum_attack = 0.65           # 上升平滑
spectrum_release = 0.88          # 衰减平滑

# 星空氛围（背景着色器）
stars = 1                        # 0 = 关闭星空（仅渐变）
stars_density = 0.2              # 0~1，星星数量
stars_twinkle = 0.85             # 0~1，闪烁强度
stars_speed = 1.0                # 0~3，漂移速度
stars_brightness = 1.0           # 0~2，亮度
stars_meteor = 0.35              # 0~1，流星强度（0=关闭）
stars_nebula = 0.25              # 0~1，星云强度（0=关闭）

[playback]
default_volume = 0.80
loop_mode = all                  # all / one / random / off
desktop_lyrics = 0               # 1 = 启动显示桌面歌词
desktop_lyrics_size = 30          # 20~48，当前行字号
desktop_lyrics_opacity = 0.55     # 0.2~1.0，背景不透明度

[audio]
# eq_0..eq_9 对应 31.25/62.5/125/250/500/1k/2k/4k/8k/16k Hz，各 -12~+12 dB
eq_enabled = 0                   # 0/1：启动时是否启用
eq_preamp = 0                    # 整体增益 -12~+12 dB
eq_0 = 0
eq_5 = 0

[text]
# 字体（缺省自动回退 微软雅黑 -> Segoe UI -> Arial）
# font_path = C:/Windows/Fonts/msyh.ttc
font_size_title = 26
font_size_info = 17
font_size_toast = 19
font_size_list = 16

[plugins]
plugins = 1                      # 0 = 关闭插件系统
builtin_ui = 1                   # 0 = 跳过内置界面
builtin_background = 1           # 0 = 纯黑背景

[files]
# music_dir = D:/Music
```

`yiamusic.settings` 由程序维护，一般不需要手改；删除它会回到 ini + 默认值。

## 架构

```
yiamusic.exe              # 薄启动器：加载 yiacore.dll 并调用 yia_core_entry
yiacore.dll               # 核心功能库（下述全部模块编译于此，导出 logger/memory/入口）
├── src/
│   ├── main.c            # 薄启动器：LoadLibrary yiacore.dll（core=0 可跳过）
│   ├── app/              # 顶层应用上下文：模块编排、播放状态、歌曲列表
│   │   ├── app.*           # 生命周期 / 主循环 / 快捷键 / 播放控制
│   │   ├── app_state.*     # yiamusic.settings / yiamusic.state 读写与恢复（从 app.c 拆出）
│   │   ├── track_meta.*    # 曲目元数据缓存：按路径惰性读标签，URL 不联网
│   │   ├── media_keys.*    # 全局媒体键：RegisterHotKey + 主循环处理（钩子只置位）
│   │   ├── window_frame.*  # 无边框窗口：自实现拖拽 / 八向缩放 / F11 全屏 / DWM 圆角投影
│   │   ├── plugins.*       # 插件宿主：扫描/白名单/SEH 崩溃隔离/Host API（sdk/yia_plugin.h）
│   │   └── core_entry.*    # 核心入口 yia_core_entry（启动器调用）
├── audio/
│   ├── audio_decoder.*    # FFmpeg 解码：SDL AVIO 供数（UTF-8 路径）、解码、重采样、元数据、seek
│   ├── audio_player.*     # 解码线程 + PCM 环形队列（音频回调零解码）、异步 seek、音量、无缝接歌
│   ├── audio_eq.*         # 10 段 peaking 均衡器（RBJ，解码线程写环前就地处理）
│   ├── audio_fft.*        # 自实现 FFT（旋转因子查表）：幅值、平滑、归一化、峰值衰减
│   └── lyrics.*           # .lrc 歌词解析（UTF-8/UTF-16/GBK、多时间戳、offset、HTML 实体）
├── render/
│   ├── render_gpu.*       # SDL3 GPU：设备/管线/缓冲，运行时编译 HLSL(DXBC SM5.1)
│   └── render_text.*      # SDL3_ttf：字形光栅化、多页 R8 图集（LRU 淘汰）、GPU 纹理、行布局缓存
├── plugins/builtin_ui.*  # 内置界面插件：编排 / 事件 / 交互
├── plugins/ui_theme.*    # 颜色令牌：主题槽 + accent→accent2 渐变（无颜色字面量）
├── plugins/ui_layout.*   # 布局令牌：基准 1280×800 的几何/比例，按窗口每帧重算
├── utils/utils.*          # UTF-8 处理、目录扫描、时间格式化、路径处理
├── utils/memory.*         # 统一内存分配层 yia_malloc/calloc/realloc/strdup/free
├── config/config.*        # 运行时配置（yiamusic.ini，支持 [section] 分段）
└── config/settings.*      # 上次会话状态（yiamusic.settings，tmp+rename 原子写）
src/shaders/*.hlsl  # 背景渐变 / 颜色图元 / 文字 三组着色器（构建期嵌入 yiacore.dll）
```

模块间低耦合：头文件只暴露最小接口（不透明结构体 + 函数原型），实现细节全部在 `.c` 内部。

## 歌词与文字过渡

歌词以连续平滑滚动跟随播放（指数缓动，非逐行跳变），行与行之间按距离渐变明暗；切歌时标题/艺术家渐显。

## 歌词

把与音频**同名的 `.lrc` 文件**放在同一目录（`歌.mp3` → `歌.lrc`，网易云 / QQ 音乐下载的标准格式即可）：

```lrc
[ti:曲名]
[00:12.00]第一句歌词
[00:18.50][01:40.00]支持一行多时间戳
[00:25.10]第三句
```

播放时在画面上部显示当前行附近的歌词视口（5 行，按距离渐变明暗），切行以固定时长平滑滑动。行布局缓存：每行按基档字号布局一次，动画期间仅 scale 变换（零重排、GPU 连续缩放），字号与行距随窗口/全屏尺寸自动放大。没有 `.lrc` 时自动隐藏，不影响播放。

## 插件系统

宿主启动时扫描 exe 同目录 `plugins/*.dll`（ini 里 `plugins = 0` 可整体关闭）。
插件为纯 C 接口（`sdk/yia_plugin.h`，零依赖），任何语言/编译器只要能产出导出
`yia_plugin_query` 的动态库即可。**版本协商**：宿主从自身版本向下逐级询问，旧插件按自己能接受的版本
以前缀兼容方式加载（函数表只追加字段）。**任何一步失败——缺符号、版本不兼容、create
返回 NULL、回调中崩溃——宿主都会禁用该 DLL 并写入日志，不影响其他插件与播放**。

```c
#include "yia_plugin.h"

static void* create(const yia_host_api* api, void* host, uint32_t size) {
    /* 保存 api/host，返回实例指针（userdata） */
    return (void*)1;
}

YIA_PLUGIN_EXPORT const yia_plugin_desc* yia_plugin_query(uint32_t ver) {
    static yia_plugin_desc desc = {0};
    desc.api_version = YIA_PLUGIN_API_VERSION;
    desc.name = "my_plugin";
    desc.create = create;
    desc.cbs.on_event    = ...;  /* 事件：切歌/seek/音量/拖入/歌词行/状态变化 */
    desc.cbs.on_metadata = ...;  /* v2：曲目元数据就绪（切歌 / 无缝接歌后触发） */
    desc.cbs.on_spectrum = ...;  /* v3：每帧频谱 bars/peaks/energy（零拷贝，需拷贝再保存） */
    desc.cbs.on_key      = ...;  /* 键盘拦截：返回 1 即吃掉按键 */
    desc.cbs.on_draw     = ...;  /* 每帧自绘：四边形/圆角矩形/圆/文字/测量 */
    return &desc;
}
```

宿主 API（`create` 收到的函数表）可定制/查询：

| 分类 | 能力 |
| --- | --- |
| 播放控制 | play/pause/next/prev/seek、位置/时长/状态、音量、**倍速**、循环模式 |
| 播放列表 | 曲目数/当前序号/路径、载入指定曲目、批量添加文件、`remove_track` 删除曲目（删当前曲自动停止并复位，自动落盘） |
| 元数据歌词 | 曲目信息（标题/艺术家/专辑/时长）、歌词行数/时间/文本/定位 |
| 频谱数据 | 幅值条数组、整体能量、时域波形（做你自己的可视化） |
| 配置只读 | 按 yiamusic.ini 键名读取 int/float/string |
| 插件配置（v3） | `config_get` / `config_set`：插件自有键值，即时落盘 `plugins/plugins.cfg`（临时文件+改名原子写，失败仅记日志） |
| 音效控制（v3） | `get/set_eq_gain`（按段微调，-12~+12 dB；无瞬态） |
| 绘制 | quad/圆角矩形/圆/三角/渐变/环弧/描边/UTF-8 文字/测宽/窗口尺寸（与内部 UI 同批次，GPU 合批） |
| UI 组件 | `ui_button` / `ui_checkbox` / `ui_slider` / `ui_progress_bar` / `ui_badge`（立即模式，自动处理悬停/点击/拖拽，并屏蔽宿主窗口拖拽与进度热区） |
| 收藏/歌词 | `is_favorite` / `toggle_favorite`（持久化）、`get/set_lyrics_offset`（-10..+10 秒） |
| 输入快照 | `get_mouse_state/left/pressed/released/wheel`、`mark_plugin_ui_hover`、`set_progress_dragging` |
| A-B/睡眠 | `get_ab_active/ab_start/ab_end`、`get_sleep_minutes/deadline` |
| 状态/时间 | `get_toast`（宿主缓存的提示）、`get/set_visual_style`、`get_last_activity`、`format_time` |
| 绘制追加 | `draw_text_aligned`（任意对齐）、`draw_text_ellipsized`、动态文本变体、`line_layout_*` 行布局缓存（布局一次、动画仅 scale 变换零重排） |
| 环境/状态 | `is_fullscreen`、`get_runtime_dir`（exe 目录，尾部带分隔符） |
| 主题/窗口（v12） | `get_theme_count/name/get/set_theme`（切换立即生效）、`get_ui_metrics`（安全区/进度条/行高/字号）、`set_window_size/toggle_fullscreen/minimize_window`、`get_track_info_at`（按索引元数据，惰性缓存）、`get_favorite_count/get_favorite_path`、`draw_rounded_rect_outline/draw_line/draw_text_shadow`、`ui_tabs/ui_slider_vertical/ui_tooltip`、`get_plugin_data_dir/config_delete/config_has`、`begin_text_input/end_text_input/is_text_input_active`、`request_quit`（v13，正常退出）、`set_starfield/get_starfield`（v14，实时星空参数） |
| 反馈 | 屏幕顶部 toast、写宿主日志 |

约定：回调运行在宿主主线程，须尽快返回；绘制函数只在 `on_draw` 内有效；
宿主返回的字符串在本次回调内有效。`on_spectrum` 内禁止调用绘制函数（数据回调）。
完整可编译示例见 `examples/hello_plugin.c`（构建后自动部署到
`plugins/hello_plugin.dll`：状态徽章 + 元数据/频谱回调 + K 键拦截 + UI 组件 +
"频谱条"复选框配置持久化）。

## 错误码与日志

`src/utils/logger.h|c`：项目级全局错误码体系 + 分级日志，纯 C17 标准库，
可被主程序与插件动态库共同包含（零第三方依赖）。

- 错误码 `err_code_t`：正常/空指针/内存分配/参数非法/文件不存在/IO/音频设备/解码/格式/流结束/缓冲区溢出/权限/未知，
  `err_code_get_str()` 返回静态描述
- 校验宏（do-while(0)，自动带 文件:行号(函数)）：`CHECK_RET`（失败打日志返回错误码）、
  `CHECK_PTR` / `CHECK_PTR_EX`（空指针高频检测）、`CHECK_FATAL`（打日志后 abort）
- 日志宏 `LOG_TRACE` ~ `LOG_FATAL`：固定格式 `[时间戳] [等级] 文件:行号(函数) | 内容`，
  低于 `logger_set_level()` 设定的等级直接丢弃（零格式化开销）；FATAL 输出后终止
- 默认输出 stdout；`logger_set_file_output(path)` 打开日志文件后 stdout 与文件**双写**（每次写后立即 flush，程序崩溃也不丢行）；
  源码标注线程安全扩展点（默认无锁）；启动时若旧日志超过 2MB，会转存为 `yiamusic.log.1`（只保留一份备份）
- **单实例**：命名互斥体守卫，重复启动只激活已有窗口并退出（不截断对方日志）；按进程名查找窗口，不依赖会变化的标题
- **崩溃诊断**：未处理异常时写 `yiamusic.dmp`（minidump）与 `yiamusic.crash.txt`（异常码/地址/dump 路径），可用 WinDbg 或 Visual Studio 打开；`yiamusic.exe --crash-test` 可主动触发空指针验证该链路
- 独立演示：`logger_demo` 目标（模拟打开音频/解码/设备失败全错误链路）
- **插件共享**：主程序以 `YIA_LOGGER_BUILD` 导出 logger（宿主内部/内置插件用）；第三方插件经 `api->log_ex` 使用同一输出流
  链接主程序导入库后，直接使用 `LOG_*` 宏即与宿主共享等级配置与输出流
  （Release 下自动落盘 `yiamusic.log`），示例见 `examples/hello_plugin.c`

## 运行模式（core 拆分）

- `yiamusic.exe` 是薄启动器：默认 `LoadLibrary("yiamusic.ini" 同目录的 yiacore.dll)` 并调用 `yia_core_entry`
- `core = 0`（yiamusic.ini）：跳过核心加载——此时宿主 API 不可用，仅供纯启动器测试
- `builtin_ui = 0`：核心引擎照常运行（渲染/音频/解码），但**内置界面不绘制**，
  界面完全交给插件的 `on_draw`（"只加载自己的插件"模式）
- 插件白名单：`plugins/plugins.list`（每行一个 DLL 名，# 注释）——存在时仅加载列出的插件
- **内置界面本身就是一个插件**（`builtin_ui.dll`，默认加载、优先级 0）：
  ini `builtin_ui = 0` 时核心跳过加载它，界面完全交给第三方插件的 `on_draw`

## 性能设计

- **解码线程**：后台线程把 PCM 灌入约 1.4 秒的环形队列，音频回调只取数（零解码），杜绝 underrun 抖动；seek 为异步请求，主线程立即返回
- **FFT 查表**：旋转因子启动时预计算，蝶形运算纯算术；频谱采样每帧限量抽取，突发分摊
- **GPU 批渲染**：全部图元合批，每帧一次顶点上传 + 单渲染通道四次 draw（背景渐变 → 颜色 → 文字 → 封面纹理）；字形惰性光栅化进多页 R8 图集，异步上传不阻塞帧；行布局缓存使动画期间零重排（仅 scale 变换）
- **统一内存层**：内部堆分配全部走 `yia_malloc/calloc/realloc/strdup/free`（标准库封装，便于追踪/替换分配器）；SDL API 返回的缓冲仍归 SDL 释放
- **帧内快照**：播放位置每帧只读一次音频流，UI 各处共享，锁竞争最小化

## 拖放添加音乐

从资源管理器把音乐文件或整个文件夹拖进窗口：自动扫描音频扩展名、跳过重复路径，列表为空时自动开始播放第一首新添加的曲目。

## 渲染管线说明

- 设备：`SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXBC)` + D3D12 后端
- 着色器：HLSL 在构建期由 `tools/shader_compile.c` 预编译为 DXBC 字节数组嵌入 `yiacore.dll`（内置 6 个零运行时编译；插件自定义管线仍由宿主运行时 D3DCompile，故发布包带 `d3dcompiler_47.dll`）
- 帧流程：CPU 收集图元顶点 → 传输缓冲上传 → 单渲染通道内依次绘制（背景渐变 → 颜色批次 → 文字批次 → 封面纹理），VSync 呈现
- 文字：SDL3_ttf 字形按 (码点, 像素档位) 缓存进多页 2048² R8 图集（LRU 淘汰），惰性光栅化、批量上传、逐字形 GPU 缩放；歌词走行布局缓存（布局一次、动画仅 scale 变换）

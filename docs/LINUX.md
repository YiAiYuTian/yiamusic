# Linux 构建、打包与平台差异

## 依赖（Ubuntu / Debian）

```bash
sudo apt install build-essential cmake ninja-build pkg-config \
    libsdl3-dev libsdl3-ttf-dev \
    libavformat-dev libavcodec-dev libavutil-dev libswresample-dev libswscale-dev \
    libfreetype-dev libdbus-1-dev glslang-tools
# 中文歌词/界面字体（可选但推荐）
sudo apt install fonts-noto-cjk
```

Fedora 对应：`SDL3-devel SDL3_ttf-devel ffmpeg-devel freetype-devel glslang cmake ninja-build gcc`。

## 构建

```bash
cmake --preset linux-gcc          # 或 linux-clang / linux-gcc-debug
cmake --build --preset linux-gcc
ctest --test-dir build/linux-gcc --output-on-failure
```

产物在 `build/linux-gcc/`：`yiamusic`、`libyiacore.so`、`plugins/builtin_ui.so`、`plugins/hello_plugin.so`。

如果 `glslangValidator` 不在 PATH：

```bash
cmake --preset linux-gcc -DGLSLANG_VALIDATOR=/path/to/glslangValidator
```

## 着色器

`src/shaders/*.hlsl` 在构建期由 `glslangValidator` 编译为 SPIR-V，生成
`build/linux-gcc/gen/include/shaders_spirv.h` 并嵌入 `libyiacore.so`；运行时零着色器编译。
插件自定义管线仍可在运行时编译 HLSL，但要求系统存在 `glslangValidator`（宿主会调用它）。

## 打包

```bash
scripts/package_linux.sh linux-gcc 1.1.1
```

产物在仓库根 `dist/`（`build/` 只放 CMake 构建树与临时打包目录，脚本会自行清理）：

- `yiamusic-<ver>-linux-<arch>.tar.gz`：运行时（与 Windows 相同的扁平目录：`yiamusic`、`libyiacore.so`、`plugins/builtin_ui.so`、`music/`、`yiamusic.ini`、`LICENSE`、`licenses/LINUX-THIRD-PARTY.txt`（依赖的 SDL3/FFmpeg 等 .so 由系统提供），不含 docs/sdk）
- 不再生成 deb 与独立 dev tar；插件开发包改用安装组件：

```bash
cmake --install build/linux-gcc --prefix build/dev --component dev
cd build/dev/plugin-dev/sample
cmake -S . -B build && cmake --build build
cmake --build build --target run
```

运行时包不内置 FFmpeg/SDL3，依赖系统库；Windows 包才带全部 DLL。

## 平台差异（当前实现）

| 能力 | Linux 状态 |
|---|---|
| 渲染 | SDL_GPU：Vulkan（SPIR-V 构建期生成） |
| 无边框窗口拖动/缩放 | 走 SDL 自绘框架（X11 正常；Wayland 全局鼠标受合成器限制） |
| 桌面歌词 | SDL 透明置顶窗口（X11 建议开启合成器；字体需 CJK 字体，缺失时回退 DejaVu 可能显示方框） |
| 全局媒体键 | MPRIS（D-Bus）`org.mpris.MediaPlayer2.yiamusic`，支持 PlayPause/Play/Pause/Next/Previous/Stop 与 PlaybackStatus；无会话总线时自动禁用 |
| 单实例 | `$XDG_RUNTIME_DIR/yiamusic.lock` 的 `flock` |
| 崩溃处理 | 信号处理 + `yiamusic.crash.txt`（backtrace） |
| 配置/日志/状态 | 与 Windows 相同，位于可执行文件同目录 |

## 已知限制

- 桌面歌词位置固定（右下角），暂不支持拖动/记忆；
- 插件运行时 HLSL 编译需要 `glslangValidator`；
- MPRIS 需要桌面会话 D-Bus（Wayland/X11 桌面默认具备）；
- Wayland 下透明窗口/全局鼠标行为取决于合成器，建议优先 X11 会话。

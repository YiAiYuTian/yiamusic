# 更新日志（三轮 30 轮改造）

## 跨平台（Linux）与打包

- CMake 平台分支：Windows 保留 vcpkg 导入树/DLL 部署；Linux 走 pkg-config + `dlopen` + `$ORIGIN` rpath，新增 `linux-gcc / linux-clang / linux-gcc-debug` 预设。
- 着色器：Linux 构建期用 `glslangValidator` 生成 SPIR-V；封面 shader 移入 `assets/shaders/image.*.hlsl`；插件自定义管线在 Linux 运行时调用 `glslangValidator`。
- 平台实现：SDL 透明置顶桌面歌词、flock 单实例、signal+backtrace 崩溃处理、字体回退（Noto CJK/DejaVu）、插件 `.so` 加载；Linux 通过 MPRIS（D-Bus）提供媒体键/桌面集成。
- 打包：`scripts/package_linux.sh` 生成 runtime tar.gz / dev tar.gz / `yiamusic_<ver>_amd64.deb`；`scripts/package_dev.ps1` 生成 Windows dev zip（含 `yiacore.lib`）。
- 验证：Windows Release 无警告 + ctest 116 checks；WSL Ubuntu 构建/ctest 通过，offscreen 运行 5s 0 ERROR/0 WARN，两个插件与插件 shader 正常。

## 交互 / 配色 / 功能 30 轮（R1–R12，进行中）

目标：修复交互与代码问题、重做明暗配色并统一语义色与对比度、新增 UI/播放器功能；每轮 Release 构建 + ctest/截图/日志验证；全程不打开音量（测试 `default_volume=0`）。

| 轮次 | 摘要 |
|---|---|
| R1 | 修复 Ctrl+F/搜索关闭后 Tab 打不开列表（关闭时 `LIST_OPEN=0`），过滤 Esc/失焦/搜索 Esc 统一收尾 |
| R2 | 新增青黛 `teal` / 暮紫 `violet` / 樱雾 `sakura` 三套深色主题，14 语义色槽 + 对比度表 |
| R3 | 新增纸白 `paper` 浅色日间主题：浅底深字、黑色遮罩、自动关星空、背景亮度 uniform；宿主 SDK 控件改为读主题槽位 |
| R4 | 设置→外观新增主题色板（ACCENT/ACCENT_2/TEXT/DIM/BG 色点）；README 六套主题画廊 |
| R5 | `Ctrl+L` 定位正在播放（抽 `list_scroll_center` 与 Tab 共用）；补上双击空白最大化 |
| R6 | `U` 桌面歌词开关：首次按键才创建置顶透明窗口，再次隐藏并同步配置 |
| R7 | 过滤/搜索命中高亮（`measure_text` 定位、FOCUS 底衬）；`YIA_UI_QUERY` 预置查询用于无焦点截图验证 |
| R8 | 主题配置/对比度单测（6 套主题名、TEXT≥4.5:1、DIM/ACCENT≥3:1）；浅色主题窗口/迷你按钮改浅底深图标 |
| R9 | 播放列表多选：`X` 勾选、`Shift+↑↓` 范围、`Ctrl+A` 全选、`Del` 批量移除、Esc 清空 |
| R10 | 桌面歌词样式设置：SDK v15 `set/get_desktop_lyrics_style`，设置第 5 页滑块，桌面歌词跟随主题取色 |
| R11 | 主题切换 UI 颜色过渡（280ms smoothstep）；`desktop_lyrics_*` 配置 clamp 单测（104 checks） |
| R12 | 背景渐变与 UI 同步过渡（宿主 `update_background_transition`），消除背景瞬变/文字渐变的割裂 |
| R13 | CHANGELOG 补全；800×500 检查设置五页/多选/EQ；清理临时截图 |
| R14 | 首次运行写入 5 个内置 EQ 预设（平直/流行/摇滚/人声/夜间），EQ 面板 `P` 循环切换 |
| R15 | EQ 面板标题行显示「预设: 名称」，手动调整后转「自定义」 |
| R16 | 歌词面板显示当前偏移「偏移 +X.Xs [ ] 调整」 |
| R17 | SDK v16 `get_theme_color_at`；色板改 6 套主题强调色并可点击切换；迷你模式浅色复检 |
| R18 | 最近播放面板 `↑↓/Home/End` 选择、`Enter` 播放 |
| R19 | 外观页 `[` / `]` 键盘循环主题 |
| R20 | 对比度单测扩展到 ACCENT_2/WARN（116 checks）；纸白 800×500 色板复检 |
| R21 | 快捷键帮助改为自适应两栏，修复 800×500 下上下越界 |
| R22 | 800×500 全量浮层审计（帮助/设置/EQ/收藏/信息卡/搜索/歌词）+ 文档补全 |
| R23 | 设置外观页新增「曲目数 / SDK 版本」 |
| R24 | 刷新 docs 截图（七行设置/色板/EQ 预设/纸白按钮）并补 README |
| R25 | 发布包 1.1.0 打包 + 静音验收（0 ERROR / 0 WARN，含新截图与 eq_presets.cfg） |
| R26 | 星空页状态行：浅色主题显示「浅色主题下自动关闭」 |
| R27 | ROADMAP 更新到 SDK v16（149 函数），补本轮状态表与已知留白 |
| R28 | Release 1.1.1 打包与静音验收（20.97 MB / 53 条目 / 0 ERROR / 0 WARN） |
| R29 | 终检：工作区干净、yiamusic.state 恢复 27/100.450、ctest 116 通过 |

## UI 优先 30 轮（R1–R26，进行中）

目标：浮层 z-order / 控件重叠治理、界面美观、UI 新功能与代码拆分；全程不打开音量（测试 `default_volume=0`）。

| 轮次 | 摘要 |
|---|---|
| R1 | 浮层清单 `docs/UI_OVERLAYS.md`；Toast 避让搜索条/信息卡并省略号收窄 |
| R2 | 浮层登记表 `ui_overlay_id` + `overlay_activate/close_all`，互斥改为显式关闭 |
| R3 | 星空参数化：`stars_density/twinkle/speed/brightness` + 开关 |
| R4 | 定位“颜色→文字→纹理”管线根因；模态浮层隐藏被覆盖层；面板安全区居中 |
| R5 | 交互遮挡：激活浮层关闭列表；阻断底层进度条；卡片热区防拖窗 |
| R6 | 星空第二层：流星 + 星云（`stars_meteor/nebula`） |
| R7 | 视觉令牌：`panel_pad/radius/row_h/title/label`；设置面板高度自适应 |
| R8 | 列表视觉：悬停淡入、序号弱化、时长/♥ 对齐、滚动条细化 |
| R9 | 歌词 7 行渐隐 + smoothstep 字号/透明度 + 当前行暖光 |
| R10 | 底栏：细进度条、末端高光、拇指光环、模式胶囊、时间层级 |
| R11 | 窗口按钮（最小化/关闭）+ SDK v13 `request_quit` |
| R12 | 迷你模式（F9，480×160）+ 封面播放/暂停 |
| R13 | 列表拖拽排序 + `Ctrl+↑↓` 移动选中行 |
| R14 | 星空设置页 + SDK v14 `set_starfield/get_starfield`；修正 tabs/slider 缩放 |
| R15 | 列表内过滤（Ctrl+F）：行号映射、Esc 关闭、无匹配空态 |
| R16 | 歌词面板（F8）：滚动阅读 + Enter 跳到选中行 |
| R17 | 可读性：DIM 提亮，hint/时长对比度 2.76→4.80:1、2.93→5.24:1 |
| R18 | 列表表头总时长 + 过滤无匹配提示 |
| R19 | 设置播放页补充睡眠定时 / A-B 状态 |
| R20 | `YIA_UI_DEBUG=1` 控件矩形/安全线调试视图；窗口按钮回到安全线内 |
| R21 | 拆分：`ui_draw`（卡片/居中/调试/路径）、`ui_panels`（歌词/迷你/帮助） |
| R22 | 文档截图更新到最新界面；清理 97 张临时截图 |
| R23 | 帮助层迁入 `ui_panels`；调试视图上移 `ui_draw` |
| R24 | 设置面板迁入 `ui_settings`（四页 + 星空滑块） |
| R25 | EQ/收藏/信息卡/最近播放迁入 `ui_panels` |
| R26 | 星空参数单测（65 checks）+ 800×500 / 1280×800 / 1920×1080 回归 |
| R27 | 文档收尾：UI 轮次更新日志 + 路线图（SDK v14/146 函数） |
| R28 | 发布打包 `-Verify` 通过；包内补 README 六张界面预览（47 条目 / 16.75 MB） |
| R29 | 全功能回归：列表/过滤/歌词面板/设置四页/EQ/信息卡/历史/收藏/帮助/主题/迷你/全屏 + CTest 65 checks |
| R30 | 最终复核：构建/CTest/打包全绿，30 轮目标收束 |

---

## 第一轮 30 轮（主题 / SDK / 引擎）

本仓库在第一轮 30 个迭代轮次内完成了主题/去硬编码、SDK v12 扩充、内置 UI 组件化、引擎能力补齐与质量/发布建设。
每轮 = Release 构建 + 冒烟/截图/日志验证 + 一个中文 commit；下列为各轮提交摘要。

| 轮次 | 摘要 |
|---|---|
| R1 | 删除补丁脚本；主题槽 7→14 并补齐两套色板 |
| R2 | 内置 UI 颜色令牌化，拆出 ui_theme 模块 |
| R3 | 布局令牌化，拆出 ui_layout；修正歌词 s² 二次缩放 |
| R4 | 背景渐变随主题；底栏/歌词衬底；标题投影 |
| R5 | 文案表 9→66 键，用户可见文案全部本地化 (zh/en) |
| R6 | 配置优先级 + yiamusic.settings 持久化 + ini 分段 |
| R7 | M1 收尾——安全区修正、回归矩阵、文档校准 |
| R8 | 列表收藏 ♥ + 右键菜单（收藏/上移/下移/移除） |
| R9 | 列表键盘导航 + F1 快捷键帮助层 |
| R10 | 音频信息卡 (I) + 最近播放 (F2)，用起闲置 SDK 能力 |
| R11 | SDK 版本协商——旧插件按前缀兼容加载 |
| R12 | SDK v12——主题控制 / UI 度量 / 窗口控制 |
| R13 | get_track_info_at + 收藏枚举；列表显示真实元数据与时长 |
| R14 | SDK v12 绘制增强——圆角描边 / 线段 / 文字投影 |
| R15 | 修复封面纹理管线 + 圆角封面/占位图（draw_album_art_ex mode 1/2） |
| R16 | 全局媒体键——RegisterHotKey + 主循环处理（不碰消息钩子内的播放器） |
| R17 | 空状态引导卡片 + 缺失音乐目录不再报 ERROR |
| R18 | SDK 组件（tabs/垂直滑块/tooltip）+ 均衡器面板（E） |
| R19 | 设置面板（F3）——外观 / 播放 / 音频三页 |
| R20 | 插件数据目录 + 配置删除/存在性（M3 收尾） |
| R21 | CTest 单元测试（52 项）+ 修复缩进 CUE 解析 |
| R22 | 拆分 app_state——会话持久化独立成模块 |
| R23 | 日志轮转 + 单实例守卫（修掉启动器的 last-error 误判） |
| R24 | 发布打包脚本补全 + 自动验收（-Verify） |
| R25 | 崩溃 minidump + --crash-test 验证开关 |
| R26 | 收藏面板（F4）——列表 / 键盘选择 / Enter 播放 |
| R27 | 搜索（/）+ 文本输入链路修复 |
| R28 | README 界面预览（6 张 960×600 截图） |
| R29 | 修复文本输入态下 Enter/↑↓ 被宿主吞掉 + 全量回归 |
| R30 | 文档收尾：更新日志、路线图状态、最终回归 |

## 里程碑（第一轮）

- **M1 主题 / 去硬编码**（R1–R7）：14 色槽双主题、文案 133 键、内置 UI 零颜色字面量、布局令牌、配置持久化与 ini 分段
- **M2 内置 UI 用满 SDK**（R8–R10、R18–R19、R26–R27）：列表收藏/右键菜单/键盘导航/帮助层、音频信息卡、最近播放、均衡器、设置面板、收藏面板、搜索
- **M3 SDK v12**（R11–R14、R20）：版本协商、主题/度量/窗口、按索引元数据、绘制增强、组件、插件数据目录/配置、文本输入（143 个宿主函数）
- **M4 引擎功能**（R15–R17、R25）：封面管线修复与圆角/占位、全局媒体键、空状态、崩溃 minidump
- **M5 质量/拆分/发布**（R21–R24、R28–R29）：CTest 52 项、app_state 拆分、日志轮转与单实例、发布包一键打包+验收、README 截图与回归

## 已知留白

- 桌面歌词目前只有 U 开关与 ini 项，尚无独立的样式/位置设置面板
- 搜索依赖键盘焦点（SDL TEXT_INPUT 语义），锁屏/无焦点时无法输入
- 列表拖拽排序需真实鼠标；键盘路径（Ctrl+↑↓）已覆盖

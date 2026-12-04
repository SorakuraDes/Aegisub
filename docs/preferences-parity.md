# Qt6 Preferences 对齐审计与执行清单

> 适用：Aegisub-next `feature` 分支 Qt6 前端（`src/qt_ui`）。
> 基线：2026-12-03 工作区；原版 wx 设置页 `src/preferences.cpp`；默认配置 `src/libresrc/default_config.json`。
> 状态：计划已记录，代码未开工。每完成一个子阶段：勾选 §7 复选框、更新 §7.1 进度表，并在 [qt6-frontend.md](qt6-frontend.md) 顶部新增对应的 `## Stage 31x` 记录。
> 必读：开工前先读 [qt6-frontend.md](qt6-frontend.md) 的 §4/§5/§6/§7（见 §1）。
> 边界：只改 `src/qt_ui/` 与本文件/交接文档；不改 `src/` 原版 wx 界面与 `libaegisub/` 核心。

## 1. 必读上下文

行号是当前快照，后续以标题与符号名为准。

| 主题 | 位置 | 用途 |
|---|---|---|
| 构建与运行 | [qt6-frontend.md](qt6-frontend.md) §4（约 596–641 行） | `bash .build-tools/build_ninja.sh ...`；裸 `ninja -C build` 在本机沙箱会失败；Qt 6.6.3 路径 |
| 关键坑 | §5（约 642–717 行） | 2/3 头文件顺序、6 charset、9 qrc 用 Loader、15/21/26 撤销/回填/表单守卫、41 拖拽松手才提交、45 `textEdited`、56/57/61 异常与日志、58 `?local`、62 UTF-16、69 测试关掉 Load Linked Files、70 拖动中不回读标签 |
| 已知限制 | §6（约 732–757 行） | `Audio/Cache/Type=2` 未接、音视频/网格/自动化的既有缺口 |
| 验证方式 | §7（约 759–852 行） | 离屏 Qt 测试环境、截图、UI Automation 约定 |
| Preferences 历史 | Stage 15B（约 352 行）、18A（275）、18B（266）、23（162）、25（128）、30A（16）、30B（7） | 现有页面、颜色覆盖、热键页、字体浏览的既有契约 |
| 目录与架构 | §2（471–518）、§3（542–595） | 新文件放哪、QML/VM/Options 数据流 |
| 测试入口 | `src/qt_ui/main.cpp`（175–204）、`src/qt_ui/meson.build`（304–447） | `--stageX` 分发、测试目标与 `meson test` 注册 |
| 原版设置 | `src/preferences.cpp`、`src/preferences_base.cpp`、`src/libresrc/default_config.json` | 页面/控件类型/键与默认值 |
| Qt 设置 | `src/qt_ui/PreferencesWindow.qml`、`src/qt_ui/viewmodels/preferences_vm.*` | 现有 `fields`、颜色数组、`settings[]` 白名单 |

### 1.1 开工前逐项确认

- [ ] 读 [qt6-frontend.md](qt6-frontend.md) §4/§5/§6/§7，并至少复核 §5 的坑 9/21/26/41/45/56/57/61/69。
- [ ] 读 `src/preferences.cpp` 的 11 个页面构造与 `src/preferences_base.cpp` 的控件类型。
- [ ] 读 `src/libresrc/default_config.json` 的键、类型与默认值。
- [ ] 读 `src/qt_ui/PreferencesWindow.qml`、`src/qt_ui/viewmodels/preferences_vm.{h,cpp}`。
- [ ] 读 `src/qt_ui/main.cpp` 的测试参数分派与 `src/qt_ui/meson.build` 的测试块，确定新测试的注册方式。

## 2. 口径与计数

- **原版可配置项 157 个**（不含 Hotkeys 数据表本身；含 5 个默认样式库与 44 个颜色）。
- 状态定义：
  - `HAVE`：Qt 设置页已有控件，键与类型对应。
  - `UI`：Qt 功能已读取该键并生效，只缺设置控件。
  - `P1`：Qt 有对应渲染/行为，但选项未接线或行为语义不同。
  - `P2`：Qt 尚无对应功能，补控件前要先补功能。
  - `NA`：当前单 provider/Qt 架构不适用，或原版也是死项。
- 基线计数（31A/31B 前）：**HAVE 65 + UI 13 + P1 13 + P2 30 + NA 36 = 157**。UI 类即 31A 的 P0。
- **当前实现（31A/31B/31C-1/31C-2/31C-3/31C-4 + Stage 33）**：HAVE **123**、UI **0**、P1 **0**、P2 **0**、NA 34；§3/§4 为当前状态，记录见 §7。
- Qt 专属项（不计入 157）：`App/Language`、主题强调色、`Audio/Medusa Timing Hotkeys`、`Colour/Audio Display/Keyframe`、4 个颜色组覆盖开关、窗口/分离视频几何。

## 3. 原版设置清单（157）

每行：键、原版标签、默认值/类型、Qt 状态、计划/说明。默认值取自 `default_config.json`；长文本折叠为 `(长文本)`。

### General（8）

| 键 | 原版标签 | 默认 / 类型 | 状态 | 说明 |
| --- | --- | --- | --- | --- |
| `App/Auto/Check For Updates` | Check for updates on startup | `true` / bool | NA | Qt 无更新检查/版本对话框 |
| `App/Show Toolbar` | Show main toolbar | `true` / bool | HAVE | 主窗口顶部工具栏显隐（Stage 33） |
| `App/Save UI State` | Save UI state in subtitles files | `true` / bool | HAVE | 已有开关 |
| `App/Toolbar Icon Size` | Toolbar Icon Size | `16` / int | HAVE | 主窗口顶部工具栏图标尺寸 16–32（Stage 33） |
| `App/Auto/Load Linked Files` | Automatically load linked files | `2` / int | HAVE | 已有下拉 |
| `Limits/Undo Levels` | Undo Levels | `50` / int | HAVE | 已有数值 |
| `Limits/MRU` | Files（Recently Used Lists） | `16` / int | HAVE | 已有数值 |
| `Limits/Find Replace` | Find/Replace | `16` / int | NA | 本 fork 无消费者（死项） |

### Default styles（5）

| 键 | 原版标签 | 默认 / 类型 | 状态 | 说明 |
| --- | --- | --- | --- | --- |
| `Subtitle Format/ASS/Default Style Catalog` | New files | `Default` / string | HAVE | General 新增 Default styles 分组 |
| `Subtitle Format/MicroDVD/Default Style Catalog` | MicroDVD import | `Default` / string | NA | Qt 无 MicroDVD 导入 |
| `Subtitle Format/SRT/Default Style Catalog` | SRT import | `Default` / string | HAVE | SRT 导入器已读取该键 |
| `Subtitle Format/TTXT/Default Style Catalog` | TTXT import | `Default` / string | NA | Qt 无 TTXT 导入 |
| `Subtitle Format/TXT/Default Style Catalog` | Plain text import | `Default` / string | NA | Qt 无纯文本导入 |

### Audio（22）

| 键 | 原版标签 | 默认 / 类型 | 状态 | 说明 |
| --- | --- | --- | --- | --- |
| `Audio/Wheel Default to Zoom` | Default mouse wheel to zoom | `false` / bool | HAVE | 已有开关 |
| `Audio/Lock Scroll on Cursor` | Lock scroll on cursor | `false` / bool | HAVE | 已有开关 |
| `Audio/Snap/Enable` | Snap markers by default | `true` / bool | HAVE | 已有开关 |
| `Audio/Auto/Focus` | Auto-focus on mouse over | `false` / bool | HAVE | 悬停聚焦音频面板（热键上下文） |
| `Audio/Plays When Stepping Video` | Play audio when stepping in video | `false` / bool | HAVE | 视频单帧步进时试听该帧 |
| `Audio/Drag Timing` | Left-click-drag moves end marker | `true` / bool | HAVE | 空白处左拖改 End（当前固定改 Start） |
| `Timing/Default Duration` | Default timing length (ms) | `3000` / int | HAVE | 已有数值 |
| `Audio/Lead/IN` | Default lead-in length (ms) | `100` / int | HAVE | 已有数值 |
| `Audio/Lead/OUT` | Default lead-out length (ms) | `350` / int | HAVE | 已有数值 |
| `Audio/Start Drag Sensitivity` | Marker drag-start sensitivity (px) | `8` / int | HAVE | 替换固定 6px 抓取半径 |
| `Audio/Line Boundaries Thickness` | Line boundary thickness (px) | `2` / int | HAVE | 波形红/蓝/音节线笔宽 |
| `Audio/Snap/Distance` | Maximum snap distance (px) | `8` / int | HAVE | 已有数值 |
| `Audio/Inactive Lines Display Mode` | Show inactive lines | `3` / int | HAVE | 波形绘制非活动行 |
| `Audio/Display/Draw/Inactive Comments` | Include commented inactive lines | `false` / bool | HAVE | 非活动行包含注释 |
| `Audio/Display/Draw/Keyframes in Dialogue Mode` | Keyframes in dialogue mode | `true` / bool | HAVE | 按模式控制紫线 |
| `Audio/Display/Draw/Keyframes in Karaoke Mode` | Keyframes in karaoke mode | `true` / bool | HAVE | 按模式控制紫线 |
| `Audio/Display/Draw/Cursor Time` | Cursor time | `true` / bool | HAVE | 波形上绘制游标时间 |
| `Audio/Display/Draw/Video Position` | Video position | `true` / bool | HAVE | 波形上绘制视频位置 |
| `Audio/Display/Draw/Seconds` | Seconds boundaries | `true` / bool | HAVE | 绘制秒线 |
| `Audio/Display/Waveform Style` | Waveform Style | `0` / int | HAVE | Maximum / Maximum + Average |
| `Audio/Karaoke/Font Face` | Font Face（Audio labels） | `Verdana` / string | HAVE | Audio labels 字体族 |
| `Audio/Karaoke/Font Size` | Font Size（Audio labels） | `9` / int | HAVE | Audio labels 字号 |

### Video（14）

| 键 | 原版标签 | 默认 / 类型 | 状态 | 说明 |
| --- | --- | --- | --- | --- |
| `Video/Slider/Show Keyframes` | Show keyframes in slider | `true` / bool | HAVE | 已有开关 |
| `Tool/Visual/Autohide` | Only show visual tools when mouse is over video | `false` / bool | HAVE | 视觉工具仅悬停显示 |
| `Video/Subtitle Sync` | Seek video to line start on selection change | `true` / bool | HAVE | 已有开关 |
| `Video/Open Audio` | Automatically open audio when opening video | `true` / bool | HAVE | 已有开关 |
| `Video/Default to Video Zoom` | Default to Video Zoom | `false` / bool | HAVE | Ctrl+滚轮语义反转 |
| `Video/Disable Scroll Zoom` | Disable zooming with scroll bar | `false` / bool | HAVE | 控件（当前仅分离窗生效） |
| `Video/Reverse Zoom` | Reverse zoom direction | `false` / bool | HAVE | 控件（当前仅分离窗生效） |
| `Video/Default Zoom` | Default Zoom | `7` / int | HAVE | 打开视频时应用索引缩放 |
| `Video/Slider/Fast Jump Step` | Fast jump step in frames | `10` / int | HAVE | 已有数值 |
| `Path/Screenshot` | Screenshot save path | `?video` / path | HAVE | 截图保存路径 |
| `Subtitle/Default Resolution/Auto` | Use resolution of first video opened | `true` / bool | HAVE | 已有开关 |
| `Subtitle/Default Resolution/Width` | Default width | `1280` / int | HAVE | 已有数值 |
| `Subtitle/Default Resolution/Height` | Default height | `720` / int | HAVE | 已有数值 |
| `Video/Script Resolution Mismatch` | Match video resolution on open | `1` / int | HAVE | Never/Ask/Always set/Always resample |

### Interface（21）

| 键 | 原版标签 | 默认 / 类型 | 状态 | 说明 |
| --- | --- | --- | --- | --- |
| `App/Call Tips` | Enable call tips | `false` / bool | HAVE | GetCalltip 提示 |
| `Subtitle/Time Edit/Insert Mode` | Overwrite in time boxes | `true` / bool | HAVE | 时间框覆盖输入 |
| `Subtitle/Edit Box/Soft Line Break` | Shift+Enter adds \n | `false` / bool | HAVE | 已有开关 |
| `Subtitle/Highlight/Syntax` | Enable syntax highlighting | `true` / bool | HAVE | 已有开关 |
| `Path/Dictionary` | Dictionaries path | `?user/dictionaries` / path | HAVE | 目录浏览 |
| `Subtitle/Edit Box/Font Face` | Font Face（Edit Box） | `(空)` / string | HAVE | 已有字体下拉 |
| `Subtitle/Edit Box/Font Size` | Font Size（Edit Box） | `10` / int | HAVE | 已有数值 |
| `Subtitle/Character Limit` | Maximum characters per line | `40` / int | HAVE | 已有数值 |
| `Subtitle/Character Counter/CPS Warning Threshold` | Characters Per Second Warning Threshold | `15` / int | HAVE | 已有数值 |
| `Subtitle/Character Counter/CPS Error Threshold` | Characters Per Second Error Threshold | `30` / int | HAVE | 已有数值 |
| `Subtitle/Character Counter/Ignore Whitespace` | Ignore whitespace | `true` / bool | HAVE | 已有开关 |
| `Subtitle/Character Counter/Ignore Punctuation` | Ignore punctuation | `true` / bool | HAVE | 已有开关 |
| `Subtitle/Grid/Focus Allow` | Focus grid on click | `true` / bool | HAVE | 点击是否抢焦点 |
| `Subtitle/Grid/Highlight Subtitles in Frame` | Highlight visible subtitles | `true` / bool | HAVE | 当前帧可见行高亮 |
| `Subtitle/Grid/Hide Overrides Char` | Hide overrides symbol | `☀` / string | HAVE | 已有文本框 |
| `Subtitle/Grid/Font Face` | Font Face（Grid） | `Tahoma` / string | HAVE | 已有字体下拉 |
| `Subtitle/Grid/Font Size` | Font Size（Grid） | `8` / int | HAVE | 已有数值 |
| `Tool/Translation Assistant/Skip Whitespace` | Skip over whitespace | `true` / bool | HAVE | 已有开关 |
| `Tool/Visual/Shape Handle Size` | Shape handle size | `3` / int | HAVE | 替换 3.5 常量 |
| `Tool/Colour Picker/Restrict to Window` | Restrict Screen Picker to Window | `false` / bool | NA | Qt 无屏幕取色 |
| `App/Dark Mode` | Enable experimental dark mode (restart required) | `false` / bool | HAVE | Appearance 页 |

### Colors（44）

| 键 | 原版标签 | 默认 / 类型 | 状态 | 说明 |
| --- | --- | --- | --- | --- |
| `Colour/Audio Display/Play Cursor` | Play cursor | `rgb(255,255,255)` / color | HAVE | 颜色覆盖组 |
| `Colour/Audio Display/Line boundary Start` | Line boundary start | `rgb(216, 0, 0)` / color | HAVE | 颜色覆盖组 |
| `Colour/Audio Display/Line boundary End` | Line boundary end | `rgb(0, 0, 216)` / color | HAVE | 颜色覆盖组 |
| `Colour/Audio Display/Line Boundary Inactive Line` | Line boundary inactive line | `rgb(190,190,190)` / color | HAVE | 随非活动行绘制 |
| `Colour/Audio Display/Syllable Boundaries` | Syllable boundaries | `rgb(255,255,0)` / color | HAVE | Colors 页已补齐（31A） |
| `Colour/Audio Display/Seconds Line` | Seconds boundaries | `rgb(0,100,255)` / color | HAVE | 随秒线绘制 |
| `Colour/Subtitle/Background` | Background（Edit Box） | `rgb(255, 255, 255)` / color | HAVE | 编辑框背景覆盖 |
| `Colour/Subtitle/Syntax/Normal` | Normal | `rgb(0,0,0)` / color | HAVE | 高亮器已映射 |
| `Colour/Subtitle/Syntax/Comment` | Comments | `rgb(0,0,0)` / color | HAVE | 高亮器已映射 COMMENT |
| `Colour/Subtitle/Syntax/Drawing Command` | Drawing Commands | `rgb(0,0,0)` / color | HAVE | 高亮器已映射 DRAWING_CMD |
| `Colour/Subtitle/Syntax/Drawing X` | Drawing X Coords | `rgb(90,40,40)` / color | HAVE | 高亮器已映射 DRAWING_X |
| `Colour/Subtitle/Syntax/Drawing Y` | Drawing Y Coords | `rgb(40,90,40)` / color | HAVE | 高亮器已映射 DRAWING_Y |
| `Colour/Subtitle/Syntax/Underline/Drawing Endpoint` | Underline Spline Endpoints | `true` / bool | HAVE | 端点下划线开关 |
| `Colour/Subtitle/Syntax/Brackets` | Brackets | `rgb(20, 50, 255)` / color | HAVE | 高亮器已映射 |
| `Colour/Subtitle/Syntax/Slashes` | Slashes and Parentheses | `rgb(255, 0, 200)` / color | HAVE | 高亮器已映射 PUNCTUATION |
| `Colour/Subtitle/Syntax/Tags` | Tags | `rgb(90, 90, 90)` / color | HAVE | 高亮器已映射 |
| `Colour/Subtitle/Syntax/Parameters` | Parameters | `rgb(40, 90, 40)` / color | HAVE | 高亮器已映射 |
| `Colour/Subtitle/Syntax/Error` | Error | `rgb(200, 0, 0)` / color | HAVE | 高亮器已映射 |
| `Colour/Subtitle/Syntax/Background/Error` | Error Background | `rgb(255, 200, 200)` / color | HAVE | 错误背景色已实现 |
| `Colour/Subtitle/Syntax/Line Break` | Line Break | `rgb(160, 160, 160)` / color | HAVE | 高亮器已映射 |
| `Colour/Subtitle/Syntax/Karaoke Template` | Karaoke templates | `rgb(128, 0, 192)` / color | HAVE | 高亮器已映射 KARAOKE_TEMPLATE |
| `Colour/Subtitle/Syntax/Karaoke Variable` | Karaoke variables | `rgb(128, 0, 192)` / color | HAVE | 高亮器已映射 KARAOKE_VARIABLE |
| `Colour/Audio Display/Spectrum` | Spectrum | `Icy Blue` / string | NA | Qt 用 Monet 主题，无配色方案 |
| `Colour/Audio Display/Waveform` | Waveform | `Green` / string | NA | Qt 用 Monet 主题，无配色方案 |
| `Colour/Subtitle Grid/Standard` | Standard foreground | `rgb(0,0,0)` / color | HAVE | 颜色覆盖组 |
| `Colour/Subtitle Grid/Background/Background` | Standard background | `rgb(255,255,255)` / color | HAVE | 颜色覆盖组 |
| `Colour/Subtitle Grid/Selection` | Selection foreground | `rgb(0,0,0)` / color | HAVE | 颜色覆盖组 |
| `Colour/Subtitle Grid/Background/Selection` | Selection background | `rgb(206, 255, 231)` / color | HAVE | 颜色覆盖组 |
| `Colour/Subtitle Grid/Collision` | Collision foreground | `rgb(255,0,0)` / color | HAVE | 与活动行碰撞文字色 |
| `Colour/Subtitle Grid/Background/Inframe` | In frame background | `rgb(255, 253, 234)` / color | HAVE | 帧内高亮背景 |
| `Colour/Subtitle Grid/Background/Comment` | Comment background | `rgb(216, 222, 245)` / color | HAVE | 颜色覆盖组 |
| `Colour/Subtitle Grid/Background/Selected Comment` | Selected comment background | `rgb(211, 238, 238)` / color | HAVE | 选中注释背景 |
| `Colour/Subtitle Grid/Background/Open Fold` | Open fold background | `rgb(235, 235, 235)` / color | HAVE | 颜色覆盖组 |
| `Colour/Subtitle Grid/Background/Closed Fold` | Closed fold background | `rgb(200, 200, 200)` / color | HAVE | 颜色覆盖组 |
| `Colour/Subtitle Grid/Header` | Header background | `rgb(165, 207, 231)` / color | HAVE | 表头背景 |
| `Colour/Subtitle Grid/Left Column` | Left Column | `rgb(196, 236, 201)` / color | HAVE | 行号列背景 |
| `Colour/Subtitle Grid/Active Border` | Active Line Border | `rgb(255, 91, 239)` / color | HAVE | 颜色覆盖组 |
| `Colour/Subtitle Grid/Lines` | Lines | `rgb(190,190,190)` / color | HAVE | 行分隔线 |
| `Colour/Subtitle Grid/CPS Error` | CPS Error | `rgb(255,0,0)` / color | HAVE | 颜色覆盖组 |
| `Colour/Visual Tools/Lines Primary` | Primary Lines | `rgb(187, 0, 0)` / color | HAVE | 视觉覆盖层 accent |
| `Colour/Visual Tools/Lines Secondary` | Secondary Lines | `rgb(106, 32, 19)` / color | HAVE | 新增 secondaryColor 属性 |
| `Colour/Visual Tools/Highlight Primary` | Primary Highlight | `rgb(255, 169, 40)` / color | HAVE | 视觉覆盖层 highlight |
| `Colour/Visual Tools/Highlight Secondary` | Secondary Highlight | `rgb(255, 253, 185)` / color | HAVE | 新增 secondaryColor 属性 |
| `Colour/Visual Tools/Shaded Area Alpha` | Shaded Area | `0.5` / color | HAVE | 视觉覆盖层 alpha |

### Backup（6）

| 键 | 原版标签 | 默认 / 类型 | 状态 | 说明 |
| --- | --- | --- | --- | --- |
| `App/Auto/Save` | Enable（Automatic Save） | `true` / bool | HAVE | 已有开关 |
| `App/Auto/Save Every Seconds` | Interval in seconds | `60` / int | HAVE | 已有数值 |
| `Path/Auto/Save` | Path（Autosave） | `?user/autosave` / path | HAVE | 已有文本框 |
| `App/Auto/Save on Every Change` | Autosave after every change | `false` / bool | HAVE | 已有开关 |
| `App/Auto/Backup` | Enable（Automatic Backup） | `true` / bool | HAVE | 已有开关 |
| `Path/Auto/Backup` | Path（Backup） | `?user/autoback` / path | HAVE | 已有文本框 |

### Automation（5）

| 键 | 原版标签 | 默认 / 类型 | 状态 | 说明 |
| --- | --- | --- | --- | --- |
| `Path/Automation/Base` | Base path | `?data/automation/` / path | HAVE | 本地脚本 $ 解析前置 |
| `Path/Automation/Include` | Include path | `(长文本)` / string | HAVE | 已有文本框 |
| `Path/Automation/Autoload` | Auto-load path | `(长文本)` / string | HAVE | 已有文本框 |
| `Automation/Trace Level` | Trace level | `3` / int | HAVE | 已有下拉 |
| `Automation/Autoreload Mode` | Autoreload on Export | `1` / int | NA | 本 fork 无消费者（死项） |

### Advanced Audio（18）

| 键 | 原版标签 | 默认 / 类型 | 状态 | 说明 |
| --- | --- | --- | --- | --- |
| `Audio/Provider` | Audio provider | `FFmpegSource` / string | NA | Qt 固定 FFmpegSource |
| `Audio/Player` | Audio player | `(空)` / string | NA | Qt 固定 XAudio2 |
| `Audio/Cache/Type` | Cache type | `1` / int | HAVE | RAM/无缓存如实标注 |
| `Audio/Cache/HD/Location` | Path（Audio cache） | `default` / path | NA | 无 HD 缓存 provider |
| `Audio/Renderer/Spectrum/Quality` | Quality | `1` / int | NA | Qt 自研 FFT 固定参数 |
| `Audio/Renderer/Spectrum/FreqCurve` | Frequency mapping | `0` / int | NA | Qt 自研 FFT 固定参数 |
| `Audio/Renderer/Spectrum/Memory Max` | Cache memory max (MB) | `128` / int | NA | Qt 自研 FFT 固定参数 |
| `Audio/Downmixer` | Avisynth down-mixer | `ConvertToMono` / string | NA | 无 AviSynth |
| `Provider/Audio/AVS/Sample Rate` | Force sample rate | `0` / int | NA | 无 AviSynth |
| `Provider/Audio/FFmpegSource/Decode Error Handling` | Audio indexing error handling mode | `ignore` / string | HAVE | Advanced Audio 分组 |
| `Provider/FFmpegSource/Index All Tracks` | Always index all audio tracks | `true` / bool | HAVE | Advanced Audio 分组 |
| `Provider/Audio/FFmpegSource/Downmix` | Downmix to stereo | `false` / bool | HAVE | Advanced Audio 分组 |
| `Provider/Audio/BestSource/Max Cache Size` | Max BS cache size (MB) | `100` / int | NA | 未链接 BestSource |
| `Provider/Audio/BestSource/Aegisub Cache` | Use Aegisub's Cache | `true` / bool | NA | 未链接 BestSource |
| `Player/Audio/PortAudio/Device Name` | Portaudio device | `Default` / string | NA | Qt 用 XAudio2 |
| `Player/Audio/OSS/Device` | OSS Device | `/dev/dsp` / string | NA | Qt 用 XAudio2 |
| `Player/Audio/DirectSound/Buffer Latency` | Buffer latency | `100` / int | NA | Qt 用 XAudio2 |
| `Player/Audio/DirectSound/Buffer Length` | Buffer length | `5` / int | NA | Qt 用 XAudio2 |

### Advanced Video（10）

| 键 | 原版标签 | 默认 / 类型 | 状态 | 说明 |
| --- | --- | --- | --- | --- |
| `Video/Provider` | Video provider | `FFmpegSource` / string | NA | Qt 固定 FFmpegSource |
| `Subtitle/Provider` | Subtitles provider | `libass` / string | NA | Qt 固定 libass |
| `Provider/Avisynth/Memory Max` | Avisynth memory limit | `1024` / int | NA | 无 AviSynth |
| `Provider/FFmpegSource/Log Level` | Debug log verbosity | `quiet` / string | HAVE | Advanced (FFMS2) 页 |
| `Provider/Video/FFmpegSource/Decoding Threads` | Decoding threads | `-1` / int | HAVE | Advanced (FFMS2) 页 |
| `Provider/Video/FFmpegSource/Unsafe Seeking` | Enable unsafe seeking | `false` / bool | HAVE | Advanced (FFMS2) 页 |
| `Provider/Video/BestSource/Max Cache Size` | Max cache size (MB) | `1024` / int | NA | 未链接 BestSource |
| `Provider/Video/BestSource/Threads` | Decoder Threads (0 to autodetect) | `0` / int | NA | 未链接 BestSource |
| `Provider/Video/BestSource/Seek Preroll` | Seek preroll (Frames) | `12` / int | NA | 未链接 BestSource |
| `Provider/Video/BestSource/Apply RFF` | Apply RFF | `true` / bool | NA | 未链接 BestSource |

### VapourSynth（4）

| 键 | 原版标签 | 默认 / 类型 | 状态 | 说明 |
| --- | --- | --- | --- | --- |
| `Provider/Video/VapourSynth/Log Level` | Log level | `Information` / string | NA | 未链接 VapourSynth |
| `Provider/VapourSynth/Autoload User Plugins` | Load user plugins | `true` / bool | NA | 未链接 VapourSynth |
| `Provider/Video/VapourSynth/Default Script` | Default Video Script | `(长文本)` / string | NA | 未链接 VapourSynth |
| `Provider/Audio/VapourSynth/Default Script` | Default Audio Script | `(长文本)` / string | NA | 未链接 VapourSynth |

## 4. 覆盖矩阵

| 页面 | 原版 | HAVE | UI | P1 | P2 | NA |
|---|---:|---:|---:|---:|---:|---:|
| General | 8 | 6 | 0 | 0 | 0 | 2 |
| Default styles | 5 | 2 | 0 | 0 | 0 | 3 |
| Audio | 22 | 22 | 0 | 0 | 0 | 0 |
| Video | 14 | 14 | 0 | 0 | 0 | 0 |
| Interface | 21 | 20 | 0 | 0 | 0 | 1 |
| Colors | 44 | 42 | 0 | 0 | 0 | 2 |
| Backup | 6 | 6 | 0 | 0 | 0 | 0 |
| Automation | 5 | 4 | 0 | 0 | 0 | 1 |
| Advanced Audio | 18 | 4 | 0 | 0 | 0 | 14 |
| Advanced Video | 10 | 3 | 0 | 0 | 0 | 7 |
| VapourSynth | 4 | 0 | 0 | 0 | 0 | 4 |
| **合计** | **157** | **123** | **0** | **0** | **0** | **34** |

## 5. 缺口清单

### 5.1 只缺控件（13，31A/31B 已完成）

这些键在 Qt 已有消费者；只补 UI，不需要新渲染逻辑。31A 已补齐下表全部控件；31B 已接线。保留原表作为审计记录。

| 键 | 原版标签 | 已生效证据 | 计划 |
| --- | --- | --- | --- |
| `Subtitle Format/ASS/Default Style Catalog` | New files | [document_vm.cpp:377](../src/qt_ui/viewmodels/document_vm.cpp#L377) | General 新增 Default styles 分组 |
| `Subtitle Format/SRT/Default Style Catalog` | SRT import | [subtitle_format_srt.cpp:312](../src/subtitle_format_srt.cpp#L312) | SRT 导入器已读取该键 |
| `Audio/Karaoke/Font Face` | Font Face（Audio labels） | [karaoke_vm.cpp:137](../src/qt_ui/viewmodels/karaoke_vm.cpp#L137) | Audio labels 字体族 |
| `Audio/Karaoke/Font Size` | Font Size（Audio labels） | [karaoke_vm.cpp:156](../src/qt_ui/viewmodels/karaoke_vm.cpp#L156) | Audio labels 字号 |
| `Video/Disable Scroll Zoom` | Disable zooming with scroll bar | [video_vm.cpp:1407](../src/qt_ui/viewmodels/video_vm.cpp#L1407) | 控件（当前仅分离窗生效） |
| `Video/Reverse Zoom` | Reverse zoom direction | [video_vm.cpp:1409](../src/qt_ui/viewmodels/video_vm.cpp#L1409) | 控件（当前仅分离窗生效） |
| `Path/Screenshot` | Screenshot save path | [video_vm.cpp:804](../src/qt_ui/viewmodels/video_vm.cpp#L804) | 截图保存路径 |
| `Path/Dictionary` | Dictionaries path | [spell_service.cpp:17](../src/qt_ui/spell_service.cpp#L17) | 目录浏览 |
| `Colour/Audio Display/Syllable Boundaries` | Syllable boundaries | [AudioPanel.qml:37](../src/qt_ui/AudioPanel.qml#L37) | Colors 页漏列 |
| `Audio/Cache/Type` | Cache type | [audio_bridge.cpp:190](../src/qt_ui/audio_bridge.cpp#L190) | RAM/无缓存如实标注 |
| `Provider/Audio/FFmpegSource/Decode Error Handling` | Audio indexing error handling mode | [ffmpegsource_common_qt.cpp:308](../src/qt_ui/ffmpegsource_common_qt.cpp#L308) | Advanced Audio 分组 |
| `Provider/FFmpegSource/Index All Tracks` | Always index all audio tracks | [audio_provider_ffmpegsource.cpp:135](../src/audio_provider_ffmpegsource.cpp#L135) / [video_provider_ffmpegsource.cpp:174](../src/video_provider_ffmpegsource.cpp#L174) | Advanced Audio 分组 |
| `Provider/Audio/FFmpegSource/Downmix` | Downmix to stereo | [audio_provider_ffmpegsource.cpp:168](../src/audio_provider_ffmpegsource.cpp#L168) | Advanced Audio 分组 |

### 5.2 需行为接线（13，31B 已完成）

| 键 | 原版标签 | 现状 | 计划 |
| --- | --- | --- | --- |
| `Audio/Drag Timing` | Left-click-drag moves end marker | 当前空白左拖固定改 Start：[audio_waveform_item.cpp:572](../src/qt_ui/audio_waveform_item.cpp#L572)；原版按选项改 End：[audio_timing_dialogue.cpp:609](../src/audio_timing_dialogue.cpp#L609) | 空白处左拖改 End（当前固定改 Start） |
| `Audio/Start Drag Sensitivity` | Marker drag-start sensitivity (px) | 固定 `kGrabRadiusPx = 6`：[audio_waveform_item.cpp:17](../src/qt_ui/audio_waveform_item.cpp#L17) | 替换固定 6px 抓取半径 |
| `Audio/Line Boundaries Thickness` | Line boundary thickness (px) | 画笔宽度写死在 [audio_waveform_item.cpp:496](../src/qt_ui/audio_waveform_item.cpp#L496) | 波形红/蓝/音节线笔宽 |
| `Audio/Display/Draw/Keyframes in Dialogue Mode` | Keyframes in dialogue mode | 无条件绘制：[audio_waveform_item.cpp:464](../src/qt_ui/audio_waveform_item.cpp#L464) | 按模式控制紫线 |
| `Audio/Display/Draw/Keyframes in Karaoke Mode` | Keyframes in karaoke mode | 无条件绘制：[audio_waveform_item.cpp:464](../src/qt_ui/audio_waveform_item.cpp#L464) | 按模式控制紫线 |
| `Audio/Display/Draw/Cursor Time` | Cursor time | 波形未绘制游标时间 | 波形上绘制游标时间 |
| `Audio/Display/Draw/Video Position` | Video position | 波形未绘制视频位置 | 波形上绘制视频位置 |
| `Audio/Display/Draw/Seconds` | Seconds boundaries | 只有标尺刻度，没有秒线 | 绘制秒线 |
| `Video/Default Zoom` | Default Zoom | 打开视频固定 Fit：[video_vm.cpp:679](../src/qt_ui/viewmodels/video_vm.cpp#L679) | 打开视频时应用索引缩放 |
| `Subtitle/Grid/Focus Allow` | Focus grid on click | 点击网格总是 `forceActiveFocus`：[SubtitleGrid.qml:319](../src/qt_ui/SubtitleGrid.qml#L319) | 点击是否抢焦点 |
| `Tool/Visual/Shape Handle Size` | Shape handle size | 覆盖层固定 `handle_radius = 3.5`：[visual_overlay_item.cpp:18](../src/qt_ui/visual_overlay_item.cpp#L18) | 替换 3.5 常量 |
| `Colour/Visual Tools/Lines Secondary` | Secondary Lines | 覆盖层只有 accent/highlight：[visual_overlay_item.h:18](../src/qt_ui/visual_overlay_item.h#L18) | 新增 secondaryColor 属性 |
| `Colour/Visual Tools/Highlight Secondary` | Secondary Highlight | 覆盖层只有 accent/highlight：[visual_overlay_item.h:18](../src/qt_ui/visual_overlay_item.h#L18) | 新增 secondaryColor 属性 |

### 5.3 缺功能（30）

**音频显示（7）**

| 键 | 原版标签 | 缺失功能 / 计划 |
| --- | --- | --- |
| `Audio/Auto/Focus` | Auto-focus on mouse over | 悬停聚焦音频面板（热键上下文） |
| `Audio/Plays When Stepping Video` | Play audio when stepping in video | 视频单帧步进时试听该帧 |
| `Audio/Inactive Lines Display Mode` | Show inactive lines | 波形绘制非活动行 |
| `Audio/Display/Draw/Inactive Comments` | Include commented inactive lines | 非活动行包含注释 |
| `Audio/Display/Waveform Style` | Waveform Style | Maximum / Maximum + Average |
| `Colour/Audio Display/Line Boundary Inactive Line` | Line boundary inactive line | 随非活动行绘制 |
| `Colour/Audio Display/Seconds Line` | Seconds boundaries | 随秒线绘制 |

**视频（3）**

| 键 | 原版标签 | 缺失功能 / 计划 |
| --- | --- | --- |
| `Tool/Visual/Autohide` | Only show visual tools when mouse is over video | 视觉工具仅悬停显示 |
| `Video/Default to Video Zoom` | Default to Video Zoom | Ctrl+滚轮语义反转 |
| `Video/Script Resolution Mismatch` | Match video resolution on open | Never/Ask/Always set/Always resample |

**界面（3）**

| 键 | 原版标签 | 缺失功能 / 计划 |
| --- | --- | --- |
| `App/Call Tips` | Enable call tips | GetCalltip 提示 |
| `Subtitle/Time Edit/Insert Mode` | Overwrite in time boxes | 时间框覆盖输入 |
| `Subtitle/Grid/Highlight Subtitles in Frame` | Highlight visible subtitles | 当前帧可见行高亮 |

**语法高亮颜色（10）**

| 键 | 原版标签 | 缺失功能 / 计划 |
| --- | --- | --- |
| `Colour/Subtitle/Background` | Background（Edit Box） | 编辑框背景覆盖 |
| `Colour/Subtitle/Syntax/Comment` | Comments | 高亮器未映射 COMMENT |
| `Colour/Subtitle/Syntax/Drawing Command` | Drawing Commands | 高亮器未映射 DRAWING_CMD |
| `Colour/Subtitle/Syntax/Drawing X` | Drawing X Coords | 高亮器未映射 DRAWING_X |
| `Colour/Subtitle/Syntax/Drawing Y` | Drawing Y Coords | 高亮器未映射 DRAWING_Y |
| `Colour/Subtitle/Syntax/Underline/Drawing Endpoint` | Underline Spline Endpoints | 端点下划线未实现 |
| `Colour/Subtitle/Syntax/Slashes` | Slashes and Parentheses | 高亮器未映射 PUNCTUATION |
| `Colour/Subtitle/Syntax/Background/Error` | Error Background | 错误背景色未实现 |
| `Colour/Subtitle/Syntax/Karaoke Template` | Karaoke templates | 高亮器未映射 KARAOKE_TEMPLATE |
| `Colour/Subtitle/Syntax/Karaoke Variable` | Karaoke variables | 高亮器未映射 KARAOKE_VARIABLE |

**字幕网格颜色（6）**

| 键 | 原版标签 | 缺失功能 / 计划 |
| --- | --- | --- |
| `Colour/Subtitle Grid/Collision` | Collision foreground | 与活动行碰撞文字色 |
| `Colour/Subtitle Grid/Background/Inframe` | In frame background | 帧内高亮背景 |
| `Colour/Subtitle Grid/Background/Selected Comment` | Selected comment background | 选中注释背景 |
| `Colour/Subtitle Grid/Header` | Header background | 表头背景 |
| `Colour/Subtitle Grid/Left Column` | Left Column | 行号列背景 |
| `Colour/Subtitle Grid/Lines` | Lines | 行分隔线 |

**自动化（1）**

| 键 | 原版标签 | 缺失功能 / 计划 |
| --- | --- | --- |
| `Path/Automation/Base` | Base path | 本地脚本 $ 解析前置 |

### 5.4 不适用 / 死项（34）

- **更新（1）**：`App/Auto/Check For Updates`。Qt 无更新检查（`App/Show Toolbar` 与 `App/Toolbar Icon Size` 已在 Stage 33 接入并转为 HAVE）。
- **原版死项（2）**：`Limits/Find Replace`、`Automation/Autoreload Mode`。全仓库除设置页/默认配置外无消费者。
- **缺失导入器（3）**：`Subtitle Format/MicroDVD/Default Style Catalog`、`Subtitle Format/TTXT/Default Style Catalog`、`Subtitle Format/TXT/Default Style Catalog`。Qt 只导入 ASS/SRT。
- **屏幕取色（1）**：`Tool/Colour Picker/Restrict to Window`。Qt 取色器没有屏幕取色器。
- **音频配色方案（2）**：`Colour/Audio Display/Spectrum`、`Colour/Audio Display/Waveform`。Qt 用 Monet 主题，不跑原版 `audio_colorscheme`。
- **高级音频（14）**：`Audio/Provider`、`Audio/Player`、`Audio/Cache/HD/Location`、`Audio/Renderer/Spectrum/Quality`、`Audio/Renderer/Spectrum/FreqCurve`、`Audio/Renderer/Spectrum/Memory Max`、`Audio/Downmixer`、`Provider/Audio/AVS/Sample Rate`、`Provider/Audio/BestSource/Max Cache Size`、`Provider/Audio/BestSource/Aegisub Cache`、`Player/Audio/PortAudio/Device Name`、`Player/Audio/OSS/Device`、`Player/Audio/DirectSound/Buffer Latency`、`Player/Audio/DirectSound/Buffer Length`。Qt 固定 FFmpegSource + 自研 FFT + XAudio2，未链接 AviSynth/BestSource/PortAudio/OSS/DirectSound。
- **高级视频（7）**：`Video/Provider`、`Subtitle/Provider`、`Provider/Avisynth/Memory Max`、`Provider/Video/BestSource/Max Cache Size`、`Provider/Video/BestSource/Threads`、`Provider/Video/BestSource/Seek Preroll`、`Provider/Video/BestSource/Apply RFF`。Qt 固定 FFmpegSource + libass，未链接 AviSynth/BestSource。
- **VapourSynth（4）**：`Provider/Video/VapourSynth/Log Level`、`Provider/VapourSynth/Autoload User Plugins`、`Provider/Video/VapourSynth/Default Script`、`Provider/Audio/VapourSynth/Default Script`。Qt 未链接 VapourSynth provider。

判断依据：[src/qt_ui/meson.build](../src/qt_ui/meson.build) 的 `av_qt_core` 只链接 FFmpegSource/Dummy/Cache/libass 字幕 provider 与自研 XAudio2 播放器；未链接 AviSynth/BestSource/VapourSynth/PortAudio/OSS/DirectSound。

## 6. 结构性差异

- **无全局 Restore Defaults**：原版重置所有页面注册项 + 热键；Qt 只有热键页的 Restore Defaults。
- **无 Help 按钮**：Qt 有 Help 菜单外链，可映射 Contents；不新建帮助系统。
- **无 OK/Cancel/Apply**：Qt 即时保存，保持现状；不恢复模态语义。
- **页面层级不同**：原版是 General→Default styles、Advanced→Audio/Video/VapourSynth 的树形子页；Qt 是扁平 10 页，Colors/Hotkeys 是一级页。
- **无 Advanced 安全警告文案**。
- **部分 tooltip 缺失**：Default to Video Zoom、Disable Scroll Zoom、FFMS Downmix 等。
- **颜色覆盖机制不同**：Qt 用“组开关 + Monet 主题”，原版颜色永远生效；覆盖键只包含已实现渲染的部分。
- **页索引**：`Tool/Preferences/Page` 固定 0–9（[preferences_vm.cpp](../src/qt_ui/viewmodels/preferences_vm.cpp#L15)）；31A/31B 保持 10 页，31C 若拆页需迁移/clamp。

## 7. 执行清单

### 7.1 总进度

| 阶段 | 状态 | 完成日期 | 证据（构建/测试/截图） |
|---|---|---|---|
| 31A 补控件 + Restore Defaults | 已完成 | 2026-12-03 | Qt 目标/测试目标构建 EXIT 0；Stage 18A/18B/30B/31A 通过；全量 Qt 28/28（可写 TEMP）；全量双轨构建 EXIT 0 |
| 31B 行为接线 | 已完成 | 2026-12-03 | Qt 目标/测试目标构建 EXIT 0；Stage 31A/31B 与偏好回归通过；完整 qt-* 29/29（可写 TEMP） |
| 31C-1 音频显示 | 已完成 | 2026-12-04 | Qt 目标/测试目标构建 EXIT 0；`--stage31a`/`--stage31b`/`--stage31c1` 通过 |
| 31C-2 网格/视频 | 已完成 | 2026-12-04 | Qt 目标/测试目标构建 EXIT 0；`--stage31a`/`--stage31b`/`--stage31c1`/`--stage31c2` 通过 |
| 31C-3 编辑框高亮/调用提示 | 已完成 | 2026-12-04 | Qt 目标/测试目标与全量双轨构建 EXIT 0；`qt-ass-highlighter-test` 与 `--stage31a`/`--stage31b`/`--stage31c1`/`--stage31c2`/`--stage31c3` 通过 |
| 31C-4 自动化 Base 路径 | 已完成 | 2026-12-04 | Qt 目标与全量双轨构建 EXIT 0；`--stage31a`（121 HAVE）/ `--stage31b` / `--stage31c1`–`31c4` 与 `--stage16a` 全部通过 |

**每阶段通用验收**（细节见各阶段）：

```bash
# 本机沙箱（推荐，见 qt6-frontend.md §4）
bash .build-tools/build_ninja.sh src/qt_ui/aegisub-qt.exe
bash .build-tools/build_ninja.sh
# 在 VS 开发者环境中也允许：ninja -C build
```

测试目标默认不构建，需显式构建后运行；离屏环境设置 `QT_QPA_PLATFORM=offscreen`、`QT_QUICK_BACKEND=software`、`QT_QPA_FONTDIR=C:/Windows/Fonts`，并使用隔离的 `AEGISUB_QT_CONFIG_DIR`。涉及打开字幕的测试先把 `App/Auto/Load Linked Files` 设为 0（[坑 69](qt6-frontend.md)）。每次阶段结束更新 [qt6-frontend.md](qt6-frontend.md)：顶部新增 `## Stage 31x：...`，并更新 §1 进度表与 §2 目录树（新增文件时）。

### 7.2 Stage 31A：补控件 + 全局恢复默认（P0，13 项）

**目标**：把 13 个“功能已生效但无控件”的键接进设置页；补 `Restore Defaults` 与样式库列表。

**写域**（advisory）：`src/qt_ui/viewmodels/preferences_vm.{h,cpp}`、`src/qt_ui/PreferencesWindow.qml`、`src/qt_ui/meson.build`、`src/qt_ui/main.cpp`、`src/qt_ui/stage31a_integration_test.cpp`、`docs/`。

**逐项清单**

- [x] `Subtitle Format/ASS/Default Style Catalog` — New files（General 新增 Default styles 分组）
- [x] `Subtitle Format/SRT/Default Style Catalog` — SRT import（SRT 导入器已读取该键）
- [x] `Audio/Karaoke/Font Face` — Font Face（Audio labels）（Audio labels 字体族）
- [x] `Audio/Karaoke/Font Size` — Font Size（Audio labels）（Audio labels 字号）
- [x] `Video/Disable Scroll Zoom` — Disable zooming with scroll bar（控件（当前仅分离窗生效））
- [x] `Video/Reverse Zoom` — Reverse zoom direction（控件（当前仅分离窗生效））
- [x] `Path/Screenshot` — Screenshot save path（截图保存路径）
- [x] `Path/Dictionary` — Dictionaries path（目录浏览）
- [x] `Colour/Audio Display/Syllable Boundaries` — Syllable boundaries（Colors 页漏列）
- [x] `Audio/Cache/Type` — Cache type（RAM/无缓存如实标注）
- [x] `Provider/Audio/FFmpegSource/Decode Error Handling` — Audio indexing error handling mode（Advanced Audio 分组）
- [x] `Provider/FFmpegSource/Index All Tracks` — Always index all audio tracks（Advanced Audio 分组）
- [x] `Provider/Audio/FFmpegSource/Downmix` — Downmix to stereo（Advanced Audio 分组）
- [x] 新增 `Restore Defaults` 按钮：确认弹窗；重置 `settings[]`（保留 `Tool/Preferences/Page`）、关闭 4 个颜色覆盖组、调用 `hotkeyVM.restoreDefaults()`；重建表单。
- [x] 新增 `styleCatalogs` / `refreshStyleCatalogs()`：`AssStyleStorage::GetCatalogs()` + `"Default"` + 已引用值，排序；打开设置时刷新。
- [x] 新增测试 `qt-stage31a-preferences-parity`，登记到 `main.cpp` 与 `meson.build`；`preferences_manifest.h` 由本文件 §3 生成，测试断言 157 键状态与控件集合；设置 `AEGISUB_STAGE31A_SCREENSHOTS` 可选截图（本期未采集）。
- [x] 完成后勾选本清单、更新 7.1、在 `qt6-frontend.md` 顶部补 Stage 31A 记录。

**公共 API / 数据流**

| 变更 | 位置 | 说明 |
|---|---|---|
| `settings[]` +13 键 | `preferences_vm.cpp` | 类型/范围与 §3 一致；字符串键需在 `setOption` 的 String 分支可写 |
| `styleCatalogs()`、`refreshStyleCatalogs()` | `preferences_vm.{h,cpp}` | `QStringList`；空列表补 `Default` |
| `formRevision` | `preferences_vm.h` | 重置后递增，QML 重建表单 |
| `restoreDefaults()` | `preferences_vm.{h,cpp}` | `Reset()` 所有非默认项；颜色组关闭；flush；发信号 |
| 字段类型 `dir` / `catalog` / `section` | `PreferencesWindow.qml` | `dir` 用 `FolderDialog`；`catalog` 用动态 `styleCatalogs`；`section` 用于原版静态分组 |
| 底部 Restore Defaults | `PreferencesWindow.qml` | 确认 → 重置 → 重建表单 → 重置热键 |

数据流：控件 → `preferencesVM.setOption(key, value)` → `agi::Options` → `FlushOptions()` → `config.json`；颜色覆盖开关仍写 `qt-theme.ini`。功能侧继续用 `OPT_GET`/`OPT_SUB` 读取，不经过设置页 VM。重置流程：`Reset()` → flush → 颜色组关闭 → 发 `optionsChanged`/`colorsChanged` → `formRevision` 重建 → 热键恢复。

**边界与失败模式**

- 写盘失败沿用 `persistenceError` + `Retry Save`，不静默吞掉。
- 旧值 `Audio/Cache/Type=2` 保留为 “Hard Disk (not available)”，实际走 Lock（无 RAM 缓存），不要伪装成可用硬盘缓存。
- 目录/路径含 `?user`/`?data` 与 `|` 列表；词典/截图路径允许绝对路径。
- 样式库列表为空/读取失败时至少显示 `Default`。
- 重置时先取消热键录制、关闭可能打开的弹层；保留当前页；Qt 强调色、窗口几何不重置。
- 表单控件是一次性绑定，重置后必须重建，不能只改 VM 值（参见 §5 坑 21/26）。

**测试**

- 157 键 manifest：有控件的键必须能按 `objectName` 找到；`NA` 键必须在显式 allowlist；`UI` 键必须有控件。`preferences_manifest.h` 保留 §3 的 31A 基线状态：HAVE 与 UI 都视为应有控件，P1/P2/NA 视为当前无控件；后续阶段升级某键时同步更新 §3 与 manifest。
- 逐项通过控件写值 → 读 `config.json` → 新建 VM 重读。
- catalog 列表含 `Default`；ASS/SRT 导入读取所选库。
- Restore Defaults：改跨页选项 + 颜色组 + 热键，重置后回默认、颜色开关关闭、当前页不变、表单已重建。
- 测试使用隔离配置与 `App/Auto/Load Linked Files=0`。

**验收**

```bash
bash .build-tools/build_ninja.sh src/qt_ui/aegisub-qt.exe
bash .build-tools/build_ninja.sh
meson test -C build --no-rebuild -j1 'qt-stage31a*'
meson test -C build --no-rebuild -j1 'qt-*'
```

**31A 验证记录（2026-12-03）**

- `bash .build-tools/build_ninja.sh src/qt_ui/aegisub-qt.exe src/qt_ui/qt-stage15-integration-test.exe` 退出 0；全量双轨 `bash .build-tools/build_ninja.sh` 退出 0。
- `qt-stage31a-preferences-parity` 通过；Stage 18A/18B/30B 回归通过；当时完整 `qt-*` 28/28 通过（31B 后为 29/29；本机需把 `TEMP/TMP/TMPDIR` 指到可写目录，否则依赖 `QTemporaryDir` 的既有用例会失败）。
- 测试覆盖：157 键 manifest（78 个 HAVE/UI 控件存在、79 个 P1/P2/NA 键无控件）、13 个新键写盘/回读、样式库 fixture、`Path/Dictionary` 编辑、颜色 override、Restore Defaults（选项/颜色/热键/当前页/表单重建）。

### 7.3 Stage 31B：行为接线（P1，13 项）

**目标**：让已有渲染/交互读取选项；不改原版 wx 源。

**写域**：`src/qt_ui/viewmodels/audio_vm.*`、`src/qt_ui/audio_waveform_item.*`、`src/qt_ui/viewmodels/video_vm.*`、`src/qt_ui/SubtitleGrid.qml`、`src/qt_ui/visual_overlay_item.*`、`src/qt_ui/VideoPanel.qml`、测试与文档。

**逐项清单**

- [x] `Audio/Drag Timing` — Left-click-drag moves end marker（空白处左拖按选项改 End/Start）
- [x] `Audio/Start Drag Sensitivity` — Marker drag-start sensitivity (px)（1–15 px 抓取阈值）
- [x] `Audio/Line Boundaries Thickness` — Line boundary thickness (px)（波形红/蓝/音节线笔宽）
- [x] `Audio/Display/Draw/Keyframes in Dialogue Mode` — Keyframes in dialogue mode（按模式控制紫线）
- [x] `Audio/Display/Draw/Keyframes in Karaoke Mode` — Keyframes in karaoke mode（按模式控制紫线）
- [x] `Audio/Display/Draw/Cursor Time` — Cursor time（波形上绘制游标时间）
- [x] `Audio/Display/Draw/Video Position` — Video position（波形上绘制视频位置）
- [x] `Audio/Display/Draw/Seconds` — Seconds boundaries（绘制秒线）
- [x] `Video/Default Zoom` — Default Zoom（打开视频时应用索引缩放）
- [x] `Subtitle/Grid/Focus Allow` — Focus grid on click（点击是否抢焦点）
- [x] `Tool/Visual/Shape Handle Size` — Shape handle size（1–15 px 手柄半径）
- [x] `Colour/Visual Tools/Lines Secondary` — Secondary Lines（新增 secondaryColor 属性）
- [x] `Colour/Visual Tools/Highlight Secondary` — Secondary Highlight（新增 secondaryHighlightColor 属性）
- [x] 扩展 `AudioViewModel`：暴露 line thickness、drag sensitivity、drag target、关键帧显示开关、cursor/video/seconds 绘制开关、视频时间；`AudioWaveformItem` 订阅并应用。
- [x] 扩展 `VideoViewModel`：打开视频时应用 `Video/Default Zoom`；索引 7（wx 默认 100%）映射为 Qt Fit，避免小窗口按原生分辨率裁切，其余档按 12.5%–300% 原生缩放；内嵌滚轮缩放统一走 Disable/Reverse。
- [x] 新增 `VisualOverlayItem::secondaryColor` 并接 `Lines Secondary`/`Highlight Secondary`；`Shape Handle Size` 替换常量。
- [x] 新增测试 `qt-stage31b-preferences-behavior`，覆盖缩放初值、笔宽/命中阈值、关键帧开关、聚焦策略、次级颜色。

**验收**：同 7.1；额外跑 `qt-stage31b*` 与全量 `qt-*`；附截图开关 `AEGISUB_STAGE31B_SCREENSHOTS`。

**31B 验证记录（2026-12-03）**

- `bash .build-tools/build_ninja.sh src/qt_ui/aegisub-qt.exe src/qt_ui/qt-stage15-integration-test.exe` 退出 0；全量双轨构建退出 0。
- `qt-stage31a-preferences-parity` 重新通过（91 个 HAVE 控件存在、66 个 P2/NA 键无控件）；新增 `qt-stage31b-preferences-behavior` 通过；完整 `qt-*` 29/29。
- 31B 测试覆盖：8 个音频渲染选项实时生效、默认视频缩放 Fit/300%、视觉工具手柄大小、Lines/Highlight Secondary 颜色、网格 Focus Allow 的焦点行为。

### 7.4 Stage 31C-1：音频显示（7 项）

- [x] `Audio/Auto/Focus` — Auto-focus on mouse over（悬停聚焦音频面板（热键上下文））
- [x] `Audio/Plays When Stepping Video` — Play audio when stepping in video（视频单帧步进时试听该帧）
- [x] `Audio/Inactive Lines Display Mode` — Show inactive lines（波形绘制非活动行）
- [x] `Audio/Display/Draw/Inactive Comments` — Include commented inactive lines（非活动行包含注释）
- [x] `Audio/Display/Waveform Style` — Waveform Style（Maximum / Maximum + Average）
- [x] `Colour/Audio Display/Line Boundary Inactive Line` — Line boundary inactive line（随非活动行绘制）
- [x] `Colour/Audio Display/Seconds Line` — Seconds boundaries（随秒线绘制）

**31C-1 验证记录（2026-12-04）**

- `ninja -C build src/qt_ui/aegisub-qt.exe src/qt_ui/qt-stage15-integration-test.exe` 与全量双轨 `ninja -C build` 均退出 0。
- `qt-stage15-integration-test.exe --stage31a`（98 个 HAVE 控件存在、59 个 P2/NA 键无控件）、`--stage31b`、`--stage31c1` 均通过。
- 31C-1 测试覆盖：5 项音频显示开关/枚举与 2 项颜色覆盖实时生效、非活动行模式 0/1/2/3 与注释行过滤及视口裁剪、`ComputePeaks` RMS 均值带计算、视频单帧步进试听音频、鼠标悬停自动聚焦波形。

### 7.5 Stage 31C-2：网格/视频（10 项）

- [x] `Tool/Visual/Autohide` — Only show visual tools when mouse is over video（视觉工具仅悬停显示）
- [x] `Video/Default to Video Zoom` — Default to Video Zoom（Ctrl+滚轮语义反转）
- [x] `Video/Script Resolution Mismatch` — Match video resolution on open（Never/Ask/Always set/Always resample）
- [x] `Subtitle/Grid/Highlight Subtitles in Frame` — Highlight visible subtitles（当前帧可见行高亮）
- [x] `Colour/Subtitle Grid/Collision` — Collision foreground（与活动行碰撞文字色）
- [x] `Colour/Subtitle Grid/Background/Inframe` — In frame background（帧内高亮背景）
- [x] `Colour/Subtitle Grid/Background/Selected Comment` — Selected comment background（选中注释背景）
- [x] `Colour/Subtitle Grid/Header` — Header background（表头背景）
- [x] `Colour/Subtitle Grid/Left Column` — Left Column（行号列背景）
- [x] `Colour/Subtitle Grid/Lines` — Lines（行分隔线）

实现提示：`SubtitleGridModel` 增加帧内/碰撞 role；Header/Left Column/Lines 是 QML 布局改动；脚本分辨率不匹配复用 `ResampleDialog`；视觉工具 autohide 在 `VideoViewport` 悬停状态上控制。测试 `qt-stage31c2-grid-video`。

**31C-2 验证记录（2026-12-04）**

- `ninja -C build src/qt_ui/aegisub-qt.exe src/qt_ui/qt-stage15-integration-test.exe` 与全量双轨 `ninja -C build` 均退出 0。
- `qt-stage15-integration-test.exe` 的 `--stage31a`（108 个 HAVE 控件存在、49 个 P2/NA 键无控件）、`--stage31b`、`--stage31c1`、`--stage31c2` 均通过；`meson test` 回归（`qt-stage15-integration`、`qt-stage18a*`、`qt-stage26b*`、`qt-stage29a*`、`qt-stage30b*`、`qt-stage31a*`、`qt-stage31b*`）7/7 通过。
- 31C-2 测试覆盖：`Tool/Visual/Autohide` 悬停/拖拽显隐与重绘、`Video/Default to Video Zoom` 与 `Disable Scroll Zoom`/`Reverse Zoom` 滚轮缩放语义、`Video/Script Resolution Mismatch` 四模式（Never/Ask 弹窗/Always set/Always resample）、`Subtitle/Grid/Highlight Subtitles in Frame` 与活动行时间碰撞 `isCollision`、以及 6 项 `Colour/Subtitle Grid/*` 颜色覆盖。

### 7.6 Stage 31C-3：编辑框高亮与调用提示（12 项）

- [x] `Colour/Subtitle/Background` — Background（Edit Box）（编辑框背景覆盖）
- [x] `Colour/Subtitle/Syntax/Comment` — Comments（高亮器已映射 COMMENT）
- [x] `Colour/Subtitle/Syntax/Drawing Command` — Drawing Commands（高亮器已映射 DRAWING_CMD）
- [x] `Colour/Subtitle/Syntax/Drawing X` — Drawing X Coords（高亮器已映射 DRAWING_X）
- [x] `Colour/Subtitle/Syntax/Drawing Y` — Drawing Y Coords（高亮器已映射 DRAWING_Y）
- [x] `Colour/Subtitle/Syntax/Underline/Drawing Endpoint` — Underline Spline Endpoints（端点下划线开关）
- [x] `Colour/Subtitle/Syntax/Slashes` — Slashes and Parentheses（高亮器已映射 PUNCTUATION）
- [x] `Colour/Subtitle/Syntax/Background/Error` — Error Background（错误背景色已实现）
- [x] `Colour/Subtitle/Syntax/Karaoke Template` — Karaoke templates（高亮器已映射 KARAOKE_TEMPLATE）
- [x] `Colour/Subtitle/Syntax/Karaoke Variable` — Karaoke variables（高亮器已映射 KARAOKE_VARIABLE）
- [x] `App/Call Tips` — Enable call tips（GetCalltip 提示）
- [x] `Subtitle/Time Edit/Insert Mode` — Overwrite in time boxes（时间框覆盖输入）

实现提示：把 [ass_syntax_highlighter.cpp](../src/qt_ui/ass_syntax_highlighter.cpp) 从手工 token 映射改为复用 `agi::ass::SyntaxHighlight`/`SyntaxStyle`；错误 token 设背景色；`agi::GetCalltip`（[calltip_provider.h](../libaegisub/include/libaegisub/calltip_provider.h#L23)）在光标处弹提示；时间框覆盖输入按 `Subtitle/Time Edit/Insert Mode`。测试 `qt-stage31c3-editor`。

**31C-3 验证记录（2026-12-04）**

- `cmd /c .build-tools\build.bat src/qt_ui/aegisub-qt.exe src/qt_ui/qt-stage15-integration-test.exe src/qt_ui/qt-ass-highlighter-test.exe` 与全量双轨 `cmd /c .build-tools\build.bat` 均退出 0。
- `qt-ass-highlighter-test.exe` 退出 0；`qt-stage15-integration-test.exe` 的 `--stage31a`（120 个 HAVE 控件存在、37 个 P2/NA 键无控件）、`--stage31b`、`--stage31c1`、`--stage31c2`、`--stage31c3` 均退出 0。
- 31C-3 测试覆盖：EditBox 背景色覆盖、Comment/Drawing/Slashes/Error Background/Karaoke Template & Variable 语法高亮、`Underline/Drawing Endpoint` 开关、`App/Call Tips` 光标处标签提示与参数高亮切换、以及 `Subtitle/Time Edit/Insert Mode` 覆盖与插入双模式。

### 7.7 Stage 31C-4：自动化 Base 路径（1 项）

- [x] `Path/Automation/Base` — Base path（本地脚本 $ 解析前置）

前置：先实现 Qt 的 ASS 本地脚本列表读写与 `$`/`~`/`/` 解析（原版 [auto4_base.cpp](../src/auto4_base.cpp#L371)），否则该控件是死的；不满足前置时保持 `NA` 并在本文件更新矩阵。测试 `qt-stage31c4-automation`。

**31C-4 验证记录（2026-12-04）**

- `cmd /c .build-tools\build.bat src/qt_ui/aegisub-qt.exe src/qt_ui/qt-stage15-integration-test.exe` 与全量双轨 `cmd /c .build-tools\build.bat` 均退出 0。
- `qt-stage15-integration-test.exe` 的 `--stage31a`（121 个 HAVE 控件存在、36 个 NA 键无控件）、`--stage31b`、`--stage31c1`、`--stage31c2`、`--stage31c3`、`--stage31c4` 与 `--stage16a` 均退出 0。
- 31C-4 测试覆盖：`Path/Automation/Base` 设置控件与落盘、`AutomationViewModel` 在打开文档时按 `$`/`~`/`/` 解析并加载 `[Aegisub Project Garbage]` 中的 `Automation Scripts`、增删本地脚本回写编码（`$` 相对 Base、`~` 相对脚本、`/` 绝对路径）、以及新建文档清理本地脚本。

## 8. 风险、开放决策与假设

**风险 / 失败模式**

- `Audio/Cache/Type` 在 Qt 只区分 RAM/lock；标签必须如实，不能照搬 Hard Disk。
- Secondary colors 需要新增覆盖层属性并映射到旋转网格的次级线；只加颜色控件无效。
- 重置后控件绑定会断；必须用 `formRevision` 重建表单。
- 新增页会改 `Tool/Preferences/Page` 语义；31A/31B 保持 10 页，31C 拆页时迁移并 clamp。
- 测试打开字幕可能触发 “Load Linked Files?” 模态框；先设 `App/Auto/Load Linked Files=0`。
- 配置写盘失败必须显示 `persistenceError`，不能把 UI 值当作已保存。
- 默认样式库列表可能变化；打开设置时刷新，不做常驻监听。

**开放决策（实现时确认）**

- 页面组织：优先页内分组；只有内容明显超长时才拆 `Advanced Audio/Video` 页并迁移页索引。
- HD 缓存：若以后移植 `Audio/Cache/HD`，再把 Cache Type 扩到三项；当前不加假选项。
- Restore Defaults 范围：页面项 + 热键 + 颜色组开关；保留当前页、Qt 强调色、窗口几何。
- 默认样式库：仅 ASS 新建 + SRT 导入；MicroDVD/TTXT/TXT 保持 NA 直到导入器移植。

**假设**

- 对照基准是本仓库 wx 设置页，不是上游最新版。
- Qt 继续保持“即时保存”，不引入 OK/Cancel/Apply。
- 单 provider 架构不变；provider 选择类键继续 NA。
- 只改 `src/qt_ui/` 与文档；不提交，除非用户明确要求。

## 9. 变更记录

| 日期 | 阶段 | 摘要 | 证据 |
|---|---|---|---|
| 2026-12-03 | 初稿 | 记录 157 项审计、56 项缺口与 31A/31B/31C 执行清单 | 本文件 |
| 2026-12-03 | 31A | 补齐 13 个控件、Restore Defaults、样式库列表与 157 键 manifest 测试 | 本文件 §7.2；`src/qt_ui/preferences_manifest.h` |
| 2026-12-03 | 31B | 接线 13 项行为并补控件：音频拖拽/阈值/线宽/关键帧/游标/视频位置/秒线、默认视频缩放、网格聚焦、手柄大小、次级颜色 | 本文件 §7.3 |
| 2026-12-04 | 31C-1 | 补齐音频显示 7 项功能与设置控件：悬停聚焦、视频步进试听、非活动行（含注释过滤与颜色）、Maximum+Average 波形样式、秒线自定义颜色 | 本文件 §7.4；`src/qt_ui/stage31c1_integration_test.cpp` |
| 2026-12-04 | 31C-2 | 补齐网格与视频 10 项功能与设置控件：视觉工具 Autohide、Default to Video Zoom、Script Resolution Mismatch、帧内高亮/碰撞标红及 6 项网格颜色覆盖 | 本文件 §7.5；`src/qt_ui/stage31c2_integration_test.cpp` |
| 2026-12-04 | 31C-3 | 补齐编辑框高亮与调用提示 12 项功能与设置控件：复用 `agi::ass::SyntaxHighlight` 补齐 10 项语法/背景色与端点下划线、`App/Call Tips` 提示、`Subtitle/Time Edit/Insert Mode` 覆盖输入 | 本文件 §7.6；`src/qt_ui/stage31c3_integration_test.cpp` |
| 2026-12-04 | 31C-4 | 补齐 `Path/Automation/Base` 控件并实现 `AutomationViewModel` 本地脚本列表读写及 `$`/`~`/`/` 解析，适用 121 项设置全部对齐 | 本文件 §7.7；`src/qt_ui/stage31c4_integration_test.cpp` |
| 2026-12-04 | 33 | 新增主窗口顶部工具栏并接入 `App/Show Toolbar` 与 `App/Toolbar Icon Size` 两项 General 设置控件，manifest 升为 HAVE 123 / NA 34 | `src/qt_ui/MainToolbar.qml`、`src/qt_ui/stage33_integration_test.cpp` |

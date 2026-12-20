# DEC Private Mode：corehost 实现状态与支持能力

本文记录 corehost 当前对 DEC private mode 的实现状态和支持能力。行为规范以 [0005-dec-private-modes.md](0005-dec-private-modes.md) 为准，内部设计约束以 [0006-dec-private-modes-design.md](0006-dec-private-modes-design.md) 为准。本文不重复协议行为，只说明当前代码实际做到什么、哪些能力是明确的实现决定，以及对应的验证状态。

记录日期：2026-12-20。

验证基线：Release 构建通过；完整测试 92/92 通过；check-spelling 检查 260 个非测试 C++ 文件。

## 0. 状态说明

| 状态 | 含义 |
|---|---|
| 完整 | 主机模式本地语义、状态、查询、默认值和复位已按 0005 实现；ConPTY 模式本地状态更新、原始 VT 转发和查询转发已实现。 |
| 状态/查询保留 | 模式状态和 DECRQM 行为已实现，但 0005/0006 已明确决定不实现额外的本地效果。 |
| 按 conhost 不支持处理 | conhost 不支持且 corehost 未扩展实现的模式；主机模式忽略并返回查询 `0`，ConPTY 模式仍原样转发原始 VT，查询由终端回答。 |

以下约定适用于“逐模式状态”中的所有 ConPTY 条目：

- 除备注另有说明外，ConPTY 模式都会在本地更新模式状态，并把应用写入的原始 `CSI ? Pm h/l` 序列原样转发给终端。
- ConPTY 模式下的查询原样转发给终端，由终端回答；corehost 不生成 DECRPM。
- 主机模式下的查询由 corehost 本地生成 DECRPM。
- 未登记或未本地实现的模式和未知模式不产生本地效果；查询返回 `0`。ConPTY 仍原样转发序列和查询。47/1047/1048 是明确的 corehost 扩展，不在此列。

## 1. 总体结论

当前实现与 0005 的 2.34/2.35 状态一致：

- 模式目录包含 31 个已登记模式，统一由模式目录、parser、状态和 `private_mode_engine` 处理。
- `CSI ? Pm h/l` 最多保存并执行 32 个参数；查询只使用第一个参数；超出上限的参数不执行。
- 所有已登记模式的设置/复位参数按顺序执行；多参数中的非首参数不会被丢弃。
- 主机模式与 ConPTY 模式共享同一套模式状态和本地语义，通过编译期 Surface 区分查询回答、终端转发和 API 同步。
- 模式 47/1047/1048 是显式 corehost 扩展：按 xterm 语义实现，不与 conhost 的“不支持”行为对齐；详见 3.1 和 0005 的 2.35。
- 当前没有未记录的功能性对齐缺口。剩余限制见第 3.2 节和第 6 节，均为已做出的实现决定。
- 独立 Win32 screen buffer API 不实现完整的 `CreateConsoleScreenBuffer`；当前保持单 buffer 模型。

## 2. 支持能力

### 2.1 模式命令、查询和复位

- 支持 DECSET/DECRST 通用形式 `CSI ? Pm h`、`CSI ? Pm l`。
- 支持 DECRQM 查询 `CSI ? Pm $ p`，响应为 `CSI ? Pm ; Ps $ y`。
- 临时模式返回 `1`/`2`；派生模式 47/1047/1049 按当前备用屏幕返回 `1`/`2`；动作模式 1048 返回 `0`；模式 2027 根据会话文本测量配置返回 `3`/`4`；目录外模式返回 `0`。
- 支持多参数命令，最多处理前 32 个参数。
- 复位结果由目录元数据驱动：
  - DECSTR 只复位标记为 DECSTR 复位的模式；不退出备用屏幕，也不改变 1004/9001。
  - RIS 恢复模式初始状态；模式 47/1047/1049 切回主屏幕；1049 还处理保存槽；1004/9001 按 2.2 重新声明。
  - 派生/动作模式 47/1047/1048 不由通用复位循环写模式位；1048 的保存槽语义保持独立。
  - 光标可见性、自动换行、鼠标跟踪/编码、边距、原点等 canonical 状态按目录复位。
- 跨资源状态的复位通过 canonical owner 的操作完成，不维护重复模式位。
- 模式 2027 是永久状态，不保存独立模式位；设置/复位不改变测量配置，查询从会话配置派生。

### 2.2 控制台 API 和生命周期同步

以下 console API 变化会通过与原始 VT 相同的有序输出路径同步到终端：

- 模式 7：`ENABLE_WRAP_AT_EOL_OUTPUT` 与模式 7 是同一个状态，API 变化生成与 conhost 相同的 `CSI ? 7 h/l`。
- 模式 25：光标可见性 API 变化生成 `CSI ? 25 h/l`。
- `ENABLE_MOUSE_INPUT`：按 conhost 行为生成 `CSI ? 1003;1006 h/l`，不改变私有鼠标模式状态。
- 模式 1049：切换主/备用屏幕时生成对应的 `CSI ? 1049 h/l`。

1004/9001 的生命周期和重声明独立实现：

- ConPTY 启动发送 `CSI ? 1004 h` 和 `CSI ? 9001 h`。
- ConPTY 退出发送 `CSI ? 1004 l` 和 `CSI ? 9001 l`。
- 应用复位 1004 后重新发送 `CSI ? 1004 h`；应用复位 9001 后重新发送 `CSI ? 9001 h`。
- RIS 后重新发送 `CSI ? 1004 h` 和 `CSI ? 9001 h`。
- 1004 不绑定 `ENABLE_WINDOW_INPUT`；非 VT 输入模式下的窗口焦点变化产生 `FOCUS_EVENT`，VT 输入模式下由 1004 控制 `CSI I/O`。
- 9001 的应用可见输入状态与 ConPTY 传输状态分别维护，Surface 负责传输状态。

### 2.3 输入能力

主机模式：

- 模式 1：DECCKM 光标键编码。
- 模式 2：ANSI/VT52 键盘映射。
- 模式 8：重复键过滤。
- 模式 67：退格键 BS/DEL、Ctrl 反转、Alt 前缀。
- 模式 9001：完整 Win32 输入序列编码，包含按下/释放、重复、VK、扫描码、Unicode 和控制状态。
- 模式 1000/1002/1003：互斥鼠标跟踪过滤，支持按下/释放/滚轮、1002/1003 移动过滤、1002/1003 去重。
- 模式 1005/1006/default X10：主机窗口 VT 鼠标输出编码；1005/1006 互斥。
- 模式 1007：备用屏幕滚轮转换为光标键，受模式优先级和 DECCKM/VT52 影响。
- 模式 1004：焦点事件与 VT 焦点序列按输入模式区分。
- 模式 2004：窗口粘贴的方括号包装，只在 VT 输入、模式 2004 和配置同时满足时启用；ESC 跳过，VT 输入下处理 LF→CR 和 CRLF 过滤。
- 模式 66：保留状态和查询；按决定不实现应用键盘编码。

ConPTY 输入：

- VT 输入模式下普通终端键序列原样透传。
- Win32 输入序列按本地模式重新编码；9001 开启时生成规范 Win32 序列，关闭时生成普通 VT 输入文本，并应用模式 1/2/8/67。
- 非 VT 输入仍转换为 Win32 `KEY_EVENT`。
- 终端鼠标输入当前只解析 SGR；默认 X10 和 UTF-8 不本地解析，这是按 conhost 当前输入传输行为确定的限制。
- 鼠标输入适配不依赖私有鼠标跟踪状态，也不因备用屏幕改变投递方式。

### 2.4 输出和终端能力

- 模式 5：渲染器按全局反显和单元 SGR 反显位异或解析颜色；模式变化强制整屏重绘，不修改屏幕单元数据。
- 模式 6/69：原点模式、左右滚动边距、DECSLRM、边距感知的 ICH/DCH/IL/DL/SU/SD、换行、索引和文本换行。
- 模式 117：擦除和空白填充使用 DECECM 选择的属性/颜色规则。
- 模式 80：Sixel 显示模式两种放置/滚动规则；已保留 Sixel 解析、解码、存储和窗口渲染能力。
- 模式 1049：备用屏幕切换、光标保存/恢复和主/备用保存槽处理。
- 模式 47/1047/1048（corehost 扩展）：47 切换备用屏幕且不清空、不保存光标；1047 切换备用屏幕并在退出时清空、不保存光标；1048 执行 DECSC/DECRC；47/1047 查询当前备用屏幕状态，1048 查询返回 `0`。
- 模式 3/40：DECCOLM 许可、80/132 列切换、清屏、光标归位、原点和边距复位。
- ConPTY 原样转发所有应用 VT，包括文本、控制序列、模式、查询、图像和未知序列；不再使用固定模式白名单。
- ConPTY terminal shadow 吸收已完全建模的本地输出增量；未建模或未知序列标记为 unknown，使下一次 API 屏幕输出强制整屏显式重绘。
- LF 按 `DISABLE_NEWLINE_AUTO_RETURN` 做 conhost 的 CRLF 转换；NEL 使用回车处理。
- 所有终端写入共用一条有序路径；application VT 事务内的 raw relay 已批量写出，保持单在途 frame、无额外队列和慢终端背压。

### 2.5 代码约束状态

当前实现遵循以下结构约束：

- `console_api`、`console_kernel_ingress`、`console_session`、server ingress、frame pump、ConPTY app 等模板均显式指定 Surface/Connection，不使用默认模板实参。
- `console_api` 的 Surface 构造参数必须显式传入。
- 必然存在的依赖使用引用存储，例如 `conpty_console_surface` 持有 `pipe_carrier &`，`console_output`/`renderer_sync_input` 持有 screen/state 引用，`render_viewport` 接收 `console_state &`。
- 只有可选或瞬态数据保留指针，例如可空的 pending message、selection override 和外部 opaque context。
- 所有已登记的 DEC private mode 标识和数字常量集中在 `libconsolestate/dec_private_mode.hpp`；其他实现代码使用 `private_mode` 枚举或该文件导出的常量，不直接书写模式数字。未支持或未知模式没有常量，也不加入模式目录。

## 3. 逐模式状态

### 3.1 完整支持的模式

下表中的 ConPTY 条目遵循第 0 节的通用约定：本地状态更新、原始 VT 转发、查询由终端回答；表中重点列出主机模式本地能力。

| 模式 | 名称 | 主机模式本地实现 | 备注 |
|---:|---|---|---|
| 1 | DECCKM | 共享键盘 codec 按应用/普通光标键模式编码；ANSI/VT52 规则生效。 | ConPTY 输入对 Win32 序列重新编码。 |
| 2 | DECANM | ANSI/VT52 输出 parser、VT52 光标/擦除/字符集/识别动作、字符集软复位和键盘映射。 | ConPTY 输入 parser 固定 ANSI。 |
| 3 | DECCOLM | 受模式 40 许可；切换 80/132 列，并执行清屏、光标归位、原点和边距复位。 | 多参数中的 3 逐项执行。 |
| 5 | DECSCNM | 渲染器全局反显与单元 SGR 反显位异或；模式变化触发全量重绘。 | 不修改屏幕单元数据。 |
| 6 | DECOM | 原点相对光标定位和边距约束；设置/复位时执行需要的归位。 | 与模式 69 协同。 |
| 7 | DECAWM | 模式 7 与 `ENABLE_WRAP_AT_EOL_OUTPUT` 共享状态；输出写入按自动换行处理；API 同步。 | 输出模式与模式位为同一 canonical 状态。 |
| 8 | DECARM | 主机键盘输入按模式过滤重复事件。 | ConPTY 输入重编码时同样应用。 |
| 12 | ATT610 | 光标闪烁状态写入 `cursor_state.blinking`；渲染时序读取该状态。 | 查询/复位与其他临时模式一致。 |
| 25 | DECTCEM | 光标可见性状态；光标 API 变化同步到终端。 | 主机渲染和 ConPTY 输出共用 canonical 状态。 |
| 40 | XTERM allow DECCOLM | 只控制模式 3 是否允许切换列模式；本身不改变屏幕状态。 | 默认关闭，DECSTR/RIS 复位。 |
| 47 | 切换备用屏幕（不保存光标） | 设置切到备用屏幕，复位切回主屏幕；不保存/恢复光标；进入和退出都不清空备用屏幕。 | corehost 扩展；查询按当前备用屏幕返回 1/2。 |
| 67 | DECBKM | 键盘 codec 处理 BS/DEL、Ctrl 反转和 Alt 前缀。 | 采用 conhost 语义：设置=BS，复位=DEL。 |
| 69 | DECLRMM | 左右边距许可、边距清除、DECSLRM 和边距感知操作；设置 69 时复位行显示方向。 | `DECSTR`/RIS 清除边距。 |
| 80 | DECSDM | Sixel 显示模式启用/复位两种放置与滚动规则；保留 Sixel 能力。 | ConPTY 转发 DCS/APC 图像和模式序列。 |
| 117 | DECECM | 擦除/空白填充按模式选择保留当前颜色并清除样式/超链接，或使用默认属性/颜色。 | 统一进入擦除路径。 |
| 1000 | VT200 鼠标跟踪 | 与 1002/1003 互斥；只报告按下/释放/滚轮。 | 主机 VT 鼠标输出支持默认 X10、UTF-8、SGR 编码。 |
| 1002 | 按键事件鼠标跟踪 | 与 1000/1003 互斥；按键按住时报告移动。 | 支持去重和编码选择。 |
| 1003 | 任意事件鼠标跟踪 | 与 1000/1002 互斥；报告所有坐标变化。 | 支持去重和编码选择。 |
| 1004 | 焦点事件模式 | 非 VT 输入产生 `FOCUS_EVENT`；VT 输入由本模式控制 `CSI I/O`；不绑定 `ENABLE_WINDOW_INPUT`。 | 启动/退出/复位/RIS 重声明见 2.2。 |
| 1006 | SGR 扩展鼠标编码 | 主机 VT 鼠标输出和终端 SGR 鼠标输入支持 SGR；与 1005 互斥。 | ConPTY 终端鼠标输入解析 SGR。 |
| 1007 | Alternate Scroll | 备用屏幕滚轮转换为光标键，遵循模式优先级和 DECCKM/VT52。 | 与 2004/1004 等输入模式独立。 |
| 1047 | 切换备用屏幕（退出时清空） | 设置切到备用屏幕，复位切回主屏幕；不保存/恢复光标；进入时不清空，退出时清空备用屏幕。 | corehost 扩展；查询按当前备用屏幕返回 1/2。 |
| 1048 | 保存/恢复光标 | 设置执行 DECSC，复位执行 DECRC；无持久模式位。 | corehost 扩展；动作模式查询返回 0。 |
| 1049 | 备用屏幕（保存光标） | 切换主/备用屏幕，保存/恢复光标状态，处理主/备用保存槽；查询由屏幕当前状态派生。 | API 切屏同步发送 `CSI ? 1049 h/l`。 |
| 2004 | Bracketed Paste | 窗口粘贴按 VT 输入、模式和配置包装；ESC 跳过；VT 输入下处理 LF→CR 和 CRLF 过滤。 | ConPTY 转发模式序列。 |
| 2027 | Grapheme Cluster Mode | 永久状态由会话文本测量配置派生；查询返回 `3`/`4`；设置/复位不改变配置。 | 无独立模式位。 |
| 9001 | Win32 Input Mode | 主机键盘生成完整 Win32 输入序列；ConPTY 输入按本模式和本地键盘模式重新编码。 | 启动/退出/复位/RIS 重声明；应用状态与传输状态分离。 |

### 3.2 按决定限制支持的模式

| 模式 | 名称 | 已实现 | 明确限制 |
|---:|---|---|---|
| 64 | DECPCCM | 状态和 DECRQM 查询；保留当前一个活动页和一个可见页的设计。 | 不实现更多页面、活动页/可见页分离和多页切换。ConPTY 仍原样转发模式和查询。 |
| 66 | DECNKM | 状态和 DECRQM 查询。 | 不实现应用键盘的数字键盘编码；ConPTY 仍原样转发模式和查询。 |
| 1005 | UTF-8 扩展鼠标编码 | 主机 VT 鼠标 UTF-8 输出编码；模式状态、查询和 ConPTY 原样转发；与 1006 互斥。 | ConPTY 终端鼠标输入只解析 SGR；默认 X10 和 UTF-8 不本地解析（按 conhost 行为决定）。 |
| 2026 | Synchronized Output | 状态和 DECRQM 查询；ConPTY 原样转发。 | 不实现本地同步等待、延迟提交或超时清除；主机渲染不按该模式合并帧。 |

### 3.3 corehost 不本地实现的模式

| 模式 | 名称 | 主机模式 | ConPTY 模式 |
|---:|---|---|---|
| 其他未登记编号 | 未识别模式 | 不产生本地效果；查询返回 `0`。 | 原样转发原始 VT 和查询，由终端处理/回答。 |

## 4. 代码模块映射

| 模块 | 当前职责 |
|---|---|
| `libconsolestate/dec_private_mode.hpp` | DEC private mode 枚举和已登记模式的数字常量；模式编号的唯一来源。 |
| `libconsolestate/private_mode.hpp` | 模式目录、编号映射、查询类型、默认/复位元数据、鼠标跟踪/编码枚举和 canonical 状态存取。 |
| `libconsole/private_mode_engine.hpp` | 应用 private mode set/reset/query；主机查询回答/ConPTY 查询转发；console API 模式同步。 |
| `libvtparser/vt_parser.hpp` | 通用 private mode 命令解析、最多 32 个参数、原始序列/原始输出范围。 |
| `libconsole/vt_output_processor.hpp` | 主机/ConPTY 共用的输出 parser、apply、模式引擎和 Surface 事务。 |
| `libconsole/console_surface.hpp` | 主机 Surface、无终端 Surface 策略、主机查询响应路径。 |
| `libcorepty/conpty_console_surface.hpp` | ConPTY Surface：查询转发、模式/API 同步、1004/9001 重声明和终端重声明。 |
| `libcorepty/pipe_carrier.hpp`、`libcorepty/terminal_sink.hpp` | 有序终端输出、raw relay batch、terminal shadow、CRLF 转换和背压。 |
| `libvtstate/vtstate.hpp`、`libvtstate/apply.hpp` | 模式本地语义、边距/原点/擦除/Sixel/备用屏幕/复位动作。 |
| `libvtstate/viewport.hpp`、`libvtstate/terminal_response.hpp` | 屏幕序列化和主机查询响应构造。 |
| `libconsole/key_input.hpp`、`libconsole/mouse_input.hpp`、`libconsole/input_focus.hpp` | 主机键盘/鼠标/焦点输入编码与过滤。 |
| `libcorepty/console_kernel_ingress.hpp` | ConPTY 输入解析、Win32 输入转换、原始 VT 输出入口。 |
| `libcorewindow/real_window_app.hpp`、`real_window_source.hpp` | 窗口输入事件、焦点、鼠标、剪贴板和渲染接线。 |
| `libconsole/testing/console_kernel.hpp` | 单元测试用 `console_context`/`console_api` 装配。 |

## 5. 验证状态

### 5.1 测试

当前 Release 测试总数为 92，全部通过。与 private mode 直接相关的覆盖包括：

- Parser：`VtParser.Reference`、`VtParser.RawOutput`、`VtParser.VT52`、`VtParser.FocusSequences`。
- 模式状态、查询和本地语义：`VtState.PrivateModeQuery`、`VtState.Reference`、`VtState.ApplierState`、`VtState.SoftReset`、`VtState.HardReset`、`VtState.EraseColor`、`VtState.SixelDisplay`、`VtState.HorizontalMargins`、`VtState.AlternateScreenModes`。
- 主机渲染：`Window.RendererViewSync`、`Window.RendererBlinkTimeout`、`Window.ScrollStateSnap`。
- 主机输入：`ConsoleInput.KeyCodec`、`ConsoleInput.MouseCodec`、`Window.RealWindowKey`、`Window.RealWindowMouse`、`Window.RealWindowApp`、`Window.RealWindowSource`。
- Console API 和控制台状态：`ConsoleAPI.Reference`、`ConsoleApi.ResizeRules`、`ConsoleApi.ReadUnbuffered`、`ConsoleApi.WriteOutputClip`、`ConsoleApi.ReadOutputClip`、`ConsoleApi.ReadInputCapacity`、`ConsoleKernel.Reference`。
- ConPTY 输出和终端：`ConsoleQuery.Surface`、`ConptyIO.Surface`、`ConptyIO.PipeCarrier`、`ConptyIO.RawOutputRelay`、`TerminalSink.Reference`、`TerminalSink.Overlapped`、`TerminalSink.Backpressure`、`ConsoleOutputEquivalence.Reference`、`ConsoleOutputCursor.Reference`、`ConsoleOutputScroll.Reference`。
- ConPTY 输入和服务通路：`ConsoleKernelIngress.Reference`、`ConsoleRawIngress.Reference`、`ConsoleServerIngress.Reference`、`ConsoleServerFramePump.Reference`、`ConsoleInput.FocusAlt`、`ConsoleInput.MouseState`、`ConsoleFirstConnect.Reference`、`ConptyRealServer.Reference`。

### 5.2 性能

当前实现已执行 host/ConPTY 的 private-mode 密集、raw/API 交替和大屏输出基准。最近一次记录值（单次测量，不作为硬性阈值）如下：

| 场景 | 量 | 耗时 | 吞吐 |
|---|---:|---:|---:|
| host `console_mode_bench` | 2,097,469 UTF-16 chars | 13.978 ms | 286.207 MiB/s |
| ConPTY `private-mode-dense` | 2,149,724 bytes | 25.294 ms | 81.05 MiB/s |
| ConPTY `private-mode-api-alternate` | 530,917 bytes | 69.001 ms | 7.34 MiB/s |
| ConPTY `large-mixed-vt-cjk-output` | 25,230,110 bytes | 364.057 ms | 66.09 MiB/s |

详细命令和测量条件见 0006 的 12.2 节。

## 6. 明确不实现/保持现状的决定

以下条目不是当前遗漏的功能，而是已经确认的实现边界；在没有新的用户决定前不改变：

1. 模式 64：不实现更多页面，保留当前一个活动页和一个可见页的设计。
2. 模式 66：不实现应用键盘的数字键盘编码，只保留状态和查询。
3. 模式 2026：不实现实际同步等待、延迟提交或超时清除；保留状态、查询和 ConPTY 转发。
4. 独立 Win32 screen buffer API：不实现完整的 `CreateConsoleScreenBuffer`，保持单 buffer 模型。
5. ConPTY 终端鼠标输入：只解析 SGR；默认 X10 和 UTF-8 不本地解析。模式 1005 的主机输出编码、模式状态、查询和 ConPTY 转发已实现，但其 ConPTY 输入侧 UTF-8 解码受此限制，因此归入 3.2 而非完整支持模式。
6. 未登记编号：主机模式忽略并查询 `0`；ConPTY 原样转发并让终端回答。
7. 47、1047、1048：按 xterm 语义作为 corehost 扩展实现，与 conhost 的不支持行为刻意不同；详见 0005 的 2.35。

## 7. 文档维护

- 行为变化先更新 0005，再更新 0006/0007。
- 内部结构、Surface 契约或输出顺序变化更新 0006，并同步本文件的模块映射和验证状态。
- 新增模式、改变支持级别或作出新的不实现决定时，必须同时更新本文件的逐模式状态表。
- 本文件记录的是当前实现状态，不是新的行为规范；协议语义以 0005 为准。

# DEC Private Mode 架构设计

本文是 `0005-dec-private-modes.md` 的实现设计。行为规范以 0005 为准，本文规定如何组织代码、状态、解析和两套运行环境的边界。

## 0. 范围、约束与已确认决策

### 0.1 范围

- 本轮范围：只编写本设计文档。
- 不修改实现代码；不修改 `terminal` 目录；conhost 源码只作为行为参照。
- 后续实现只在 corehost 中进行，目标是使 corehost 在主机模式和 ConPTY 模式下与 conhost 行为一致。

### 0.2 已确认决策

1. **“两套模式”指主机模式与 ConPTY 模式**。
   - 两套环境共用模式定义、模式状态、模式语义和执行引擎。
   - 两套环境的输入来源、输出目的地、查询回答方式、终端传输状态必须隔离。
2. **模式 1004 的主机行为以 conhost 实际行为为准**：
   - 非 VT 输入模式：窗口焦点变化始终产生 `FOCUS_EVENT` 输入记录，不受 1004 控制。
   - VT 输入模式：1004 控制焦点 `CSI I/O` 序列是否产生。
   - 1004 不与 `ENABLE_WINDOW_INPUT` 绑定。
3. **多参数 private mode 的存储上限与 conhost 一致：32 个参数**。
   - 解析器保存并执行前 32 个参数，超出的参数忽略。
   - 序列仍被完整消费；超出的参数不会使整条序列退化为普通文本。
4. **鼠标输入的两套来源必须分开**：
   - `ENABLE_MOUSE_INPUT` 控制非 VT 输入模式下的 Win32 `MOUSE_EVENT`；ConPTY 下按 conhost 行为在变化时向终端发送 `CSI ? 1003;1006 h/l`。
   - 私有模式 1000/1002/1003/1006 控制 VT 输入模式的鼠标跟踪和编码；模式 1005 和默认 X10 鼠标编码不实现。
   - 两者不互相改写，不合并为同一个状态。
5. 本文中“终端输入模式”指 VT private 输入模式（例如 1、1000、1004、9001）；“控制台输入模式”指 Win32 `SetConsoleMode` 的输入模式位（例如 `ENABLE_MOUSE_INPUT`）。两者是两个不同的状态来源，不混用。
6. 已同步修正 0005 中 1004、鼠标来源和 32 参数上限的表述。

### 0.3 强制约束

- 禁止虚函数。
- 禁止延迟绑定对象：不引入 `std::function`、函数指针表、类型擦除回调、运行时多态基类。
- 不新增模式队列、事件队列、命令队列。
- 不走“只支持几个模式/几个参数”的快速路径；完整实现行为。
- 诊断内部程序错误的检查使用 `assert`，Release 中不得保留内部诊断检查。
- 对用户输入或协议允许的异常输入使用正常错误处理（忽略、返回不支持、返回错误），不得用断言替代输入校验。
- 性能必须按调用者模式设计，避免重复判断；关键路径无不必要的内存分配和全状态扫描。
- 每次修复 bug 的提交必须重新审查：根因是否修复、调用者假设是否成立、是否避开冗余判断、性能是否最优。
- 日志可以新增，修复后可以保留；未完成的诊断日志保留。

## 1. 设计不变量

实现必须始终满足以下不变量：

1. **单一模式定义来源**
   - 所有 private mode 的编号、名称、存在性、默认值、查询方式和复位属性只在一处定义。
   - parser、模式引擎、主机渲染器、ConPTY 输入/输出、控制台 API 不得各自维护一份模式清单。

2. **单一解析入口**
   - 所有应用 VT 输出共用同一个解析状态机和同一个模式命令形式。
   - parser 不理解任何具体模式号的含义；模式 1、3、12、25、1049 等不再作为 parser 特例。

3. **单一模式引擎**
   - 主机模式和 ConPTY 模式使用同一份本地模式状态和同一套本地模式语义。
   - 主机/ConPTY 的差异只在编译期选定的 Surface 中实现，不出现在模式语义或状态中。

4. **两套环境物理隔离**
   - 主机 Surface 不拥有终端输出、终端传输状态或终端 shadow。
   - ConPTY Surface 不拥有主机窗口渲染、主机窗口焦点事件生成和主机鼠标路径。
   - 不存在 `if (is_conpty)` / 运行期环境标志决定模式语义的分支。

5. **同步执行**
   - 模式命令在解析结果产生的同一控制台锁事务中完成解析、本地状态更新、查询或终端动作。
   - 不把模式变化积累到线程、事件或队列中延迟处理。

6. **查询来源唯一**
   - 主机模式：由 corehost 本地生成 DECRPM，写入应用输入通道。
   - ConPTY 模式：查询原样转发给终端；corehost 不生成 DECRPM；终端的响应经输入路径返回应用。

7. **原始 VT 顺序**
   - ConPTY 模式下，应用原始 VT 必须按应用写入顺序到达终端。
   - 模式序列、注入序列、查询、屏幕输出和 API 产生的 VT 必须进入同一个有序输出路径；禁止只用“最终状态”吞掉中间模式变化。

8. **单一权威状态**
   - 每个模式的查询值有唯一权威所有者；不允许 mode bitmap、cursor 状态、renderer 状态、输入状态各保存一份互相竞争的副本。

9. **无新增队列**
   - 不使用模式事件队列。
   - 不缓存待处理模式命令。
   - 终端输出使用单在途 frame + 背压，不增加第二层队列。
   - 查询响应复用现有输入通道，不增加查询等待队列。

## 2. 改造前根因与必须修复的缺陷（基线）

> 本节记录 0006 开始实施前的结构和根因，保留作为设计依据；当前进度见第 16 节。

### 2.1 改造前实现结构

当前模式处理分散在以下位置：

- parser 对 1、3、12、25、1049 做特殊消息分派，其余模式作为通用 private mode 参数。
- `vtstate` 的 private mode 应用循环保存 1/4 个参数并处理 47/1047/1048/1049。
- `console_state` 用 2048 位 bitset 保存模式，`mode >= 2048` 直接丢弃。
- `console_api` 解析 VT 输出，并有自己的 parser；`console_kernel_ingress` 解析原始 VT 输出，也有自己的 parser。
- `terminal_sink` 扫描模式位图并与上次快照比较，按固定白名单向终端发送最终状态。
- 主机输入、ConPTY 输入、窗口鼠标、鼠标 codec、键盘 codec、查询响应各自读取或判断部分模式。
- 主机窗口和 ConPTY 使用不同的输入生成/输出路径，但共享部分 console API 和 VT state。

### 2.2 改造前已知缺陷和根因

下列问题是架构问题，不能通过继续增加特例修复：

1. **parser 承担模式语义**
   - parser 为 1、3、12、25、1049 生成专用消息，导致这些模式在多参数列表中位置不同时行为不同。
   - parser 只保存模式的 4 个参数，其余被截断；全局参数上限是 16，和 conhost 的 32 不一致。
   - 参数数量溢出会把整条 CSI 变成普通文本，而不是按 conhost 处理。
   - 根因：语法解析和模式语义混在一起；payload 按少量特例设计。

2. **状态表示错误**
   - 4 个模式参数、2048 位 bitset 无法表示 9001；9001 永远到不了本地状态。
   - 模式状态与 cursor/input/renderer/parser 状态分散，查询需要各处拼接。
   - 根因：没有以模式 ID 为类型中心的模式表和状态所有权。

3. **输出路径分裂**
   - `console_api::parse_output_text` 与 `console_kernel_ingress::write_raw` 各有一个 parser 和 apply 路径。
   - 模式、查询、终端响应的处理逻辑在这两条路径中重复或分叉。
   - 根因：没有统一的 VT 输出处理器。

4. **ConPTY 输出与 conhost 不一致**
   - `terminal_sink` 把模式当作最终状态差异，只发送固定白名单中的 1000/1002/1003/1004/1005/1006/1015/2004/9001。
   - 它不会转发 1/2/3/5/6/7/8/12/40/64/66/67/69/80/117/2026/2027 等模式，也不会转发未知模式。
   - 它不会把 DECRQM 查询转发给终端；DSR/DA/CPR 等查询也被 corehost 本地回答。
   - 根因：输出模型只有最终状态序列化，没有原始应用 VT 透传和查询透传路径。

5. **API 与私有模式边界错误**
   - `console_api::set_mode` 把 1004 设置成 `ENABLE_WINDOW_INPUT` 位；conhost 的 1004 不是控制台输入模式位。
   - 主机窗口焦点变化完全没有生成输入事件。
   - 鼠标的 `ENABLE_MOUSE_INPUT` 与私有鼠标跟踪模式共用判断，导致非 VT 输入路径错误地依赖 VT 私有模式。
   - 根因：没有区分“控制台 API 状态”和“VT private mode 状态”。

6. **Corehost 额外模式污染 conhost 语义**
   - 47、1047、1048、1015 被当作本地模式实现；conhost 不支持这些本地模式。
   - 根因：现有模式白名单没有严格按 conhost 参考行为隔离。
   - 当前决定：47/1047/1048 作为显式 corehost 扩展重新实现；其他未要求实现的 conhost 不支持模式保持不实现。见 4.2 和 0005 的 2.35。

7. **缺少模式语义和子系统**
   - 主机模式缺少 VT52、光标键模式、按键模式、显示反显、原点模式、自动换行、边距、页面、Sixel 显示模式、同步输出、擦除颜色等 0005 语义。
   - Sixel 已有解码和窗口渲染，但模式 80 未接入图像放置；ConPTY 输出路径没有 Sixel 图像输出。
   - 鼠标跟踪粒度合并，UTF-8/默认鼠标编码没有解码；只有 SGR 路径。
   - 启动只发送 9001，不发送 1004；复位后不重新声明 1004/9001；退出清理不完整。
   - 根因：模式系统不是统一引擎，每个功能单独补分支。

8. **终端顺序和 shadow 问题**
   - 现有屏幕序列化在 writer 线程根据最终状态生成；无法同时表达应用原始 VT 的逐序列转发。
   - 原始模式和 API 模式如果同时存在，会重复或乱序。
   - 根因：没有显式区分“终端已经通过原始 VT 收到”和“由 corehost 序列化生成”的状态。

## 3. 目标架构总览

```text
应用 VT 输出 / 原始写入 / console API
                    |
                    v
       vt_output_processor<Surface>
       (解析状态机 + 模式引擎 + 查询分发)
                    |
        +-----------+----------------------------+
        |                                        |
        v                                        v
 local console state                     environment Surface
 (screen/cursor/input/parser 状态)       host_console_surface
        |                                conpty_console_surface
        |                                        |
        v                                        v
 host renderer / host input            ConPTY terminal stream
                                        + terminal shadow
```

### 3.1 组件职责

- **`vt_output_processor<Surface>`**
  - 每个 console session 唯一。
  - 拥有唯一的输出 parser 状态机、mode command 处理、查询分发和原始 VT relay。
  - 由 `console_api` 的 VT 输出路径和 `console_kernel_ingress` 的原始输出路径共同使用，不再各自拥有 parser。
  - 模板参数 `Surface` 是编译期环境策略；不使用虚函数或运行期多态。

- **`private_mode_engine<Surface>`**
  - 与 `vt_output_processor` 协作，处理模式命令（set/reset/query）。
  - 执行与 host/ConPTY 无关的本地模式语义。
  - 通过 Surface 处理终端同步、查询回答、复位后的重新声明。
  - 拥有/访问 mode catalog 和 canonical mode state；不拥有终端输出。

- **`host_console_surface`**
  - 编译期具体类型，只在主机模式装配。
  - 负责主机本地查询响应（写入应用输入通道）和主机输入/窗口相关策略。
  - 原始 VT relay、终端模式同步、终端传输状态全部为无操作；不包含任何终端 writer 指针。
  - 不拥有 ConPTY terminal shadow 或 terminal stream。

- **`conpty_console_surface`**
  - 编译期具体类型，只在 ConPTY 模式装配。
  - 负责原始应用 VT 转发、查询转发、终端模式同步、启动/退出序列、复位后的重新声明。
  - 拥有 ConPTY 终端输出路径、终端 shadow/progress、终端传输状态（1004/9001 等）。
  - 不包含主机窗口焦点、鼠标、键盘来源逻辑。

- **`console_api<Surface>` / `console_kernel_ingress<Surface>` / `console_session<..., Surface>`**
  - Surface 类型通过应用装配在编译期向下传递。
  - 不需要运行期环境枚举，不需要虚接口。
  - host app 使用 `host_console_surface`，ConPTY app 使用 `conpty_console_surface`。
  - 测试使用显式的 test surface，不依赖默认环境。

- **共享输入适配器**
  - 主机窗口输入和 ConPTY 终端输入都读取同一份 mode state。
  - 共享键盘编码/解码、鼠标 codec/过滤、焦点策略、方括号粘贴策略。
  - 输入来源的差异在输入适配器中隔离；模式语义不在两个适配器中复制。

- **原有主机 renderer**
  - 只消费主机 console state 和主机输入结果；不接触 ConPTY Surfaces。

## 4. 模式目录与状态所有权

### 4.1 模式标识和目录

- 新增强类型 `private_mode` 枚举，覆盖 conhost 支持的全部模式。
- 通过唯一的 constexpr 目录维护：
  - 模式编号；
  - 模式枚举；
  - 是否支持；
  - 初始值或初始查询方式；
  - DECSTR 行为；
  - RIS 行为；
  - 查询类别（临时、永久、派生或动作）；
  - canonical owner 的类别标识。
- 目录包含 conhost 支持的模式和 corehost 显式扩展的 47/1047/1048；模式 1005 和默认 X10 鼠标编码显式排除，1015 及其他未知号不进入有效目录。
- 47/1047/1048 按 0005 的 corehost 扩展语义实现；模式 1005 和默认 X10 鼠标编码按 0005 的排除决定不实现；未实现的 conhost 不支持模式在主机模式忽略，查询返回 0；ConPTY 模式由原始 VT relay 原样转发，本地不实现对应语义。
- 数值到枚举的查找使用编译期生成的 switch/表，不使用运行期哈希、不扫描 2048 位。
- 目录条目不得包含函数指针或回调；模式语义通过 `switch (private_mode)` 的编译期穷举实现。
- `static_assert` 检查：
  - 模式编号无重复；
  - 枚举与目录一一对应；
  - 所有受支持模式的初始/复位/查询类别齐全；
  - 所有 enum 成员在目录中存在。

### 4.2 参数与查询规则

- `CSI ? Pm1 ; Pm2 ; ... h/l`：
  - parser 最多保存前 32 个参数，按顺序交给模式引擎；
  - 超过 32 个的参数忽略，整个序列正常消费；
  - 每个数值按 conhost 规则限制到 65535；
  - 每个已保存参数逐项执行；不能只处理第一个或前四个。
- `CSI ? Pm $ p`：
  - parser 产生模式查询命令；
  - 查询使用第一个参数，和 conhost 的 DECRQM 分派一致；
  - 其余参数按 conhost 的处理丢弃，不影响原始序列转发；
  - 主机模式返回 DECRPM，ConPTY 模式不返回，只转发原始查询。
- 不支持的编号：
  - 本地模式引擎返回“无目录项”；
  - 主机模式 set/reset 忽略，查询返回 `0`；
  - ConPTY 模式仍由原始 VT relay 转发给终端；查询由终端回答。

### 4.3 canonical 状态所有权

模式状态不得重复。每个模式有一个唯一所有者：

| 模式 | 权威所有者 | 说明 |
|---|---|---|
| 1 | 终端输入模式状态 `cursor_keys_application` | 键盘编码器读取 |
| 2 | VT parser 的 ANSI/VT52 状态 | parser 读取；键盘编码器通过共享访问器读取 |
| 3 | 显示模式状态 `column_132` | 模式 40 许可时控制宽度 |
| 5 | 渲染设置 `screen_reversed` | 主机 renderer / ConPTY terminal raw；查询读同一设置 |
| 6 | 显示模式状态 `origin_mode` | 光标定位读取 |
| 7 | 输出模式状态 `auto_wrap`（与 `ENABLE_WRAP_AT_EOL_OUTPUT` 为同一状态） | 输出写入器读取；控制台输出模式和模式 7 共享 |
| 8 | 终端输入模式状态 `auto_repeat` | 键盘输入编码器读取 |
| 12 | cursor 状态 `blinking` | 光标外观读取 |
| 25 | cursor 状态 `visible` | 光标外观读取 |
| 40 | 显示模式状态 `allow_deccolm` | 模式 3 读取 |
| 47 | `screen_buffer::alternate_active()` 派生 | 不保存光标；进入/退出不清空备用屏幕 |
| 64 | 页面状态 `cursor_coupling` | 页面管理器读取 |
| 66 | 终端输入模式状态 `keypad_application` | 键盘编码器读取 |
| 67 | 终端输入模式状态 `backarrow_application` | 键盘编码器读取 |
| 69 | 显示模式状态 `allow_declrmm` | 边距操作读取 |
| 80 | Sixel 状态 `display_mode` | Sixel 放置/滚动逻辑读取 |
| 117 | 显示模式状态 `erase_color_mode` | 擦除逻辑读取 |
| 1000/1002/1003 | 终端输入模式状态 `mouse_tracking` 枚举 | 互斥枚举，不是三个独立位 |
| 1004 | 终端输入模式状态 `focus_events` | 焦点输入/编码策略读取 |
| 1006 | 终端输入模式状态 `mouse_encoding` 枚举 | 只支持 SGR；1005 和默认 X10 鼠标编码不实现 |
| 1007 | 终端输入模式状态 `alternate_scroll` | 滚轮输入路径读取 |
| 1047 | `screen_buffer::alternate_active()` 派生 | 不保存光标；退出时清空备用屏幕 |
| 1048 | 动作模式（DECSC/DECRC） | set/reset 直接执行光标保存/恢复；无模式位，查询返回 0 |
| 1049 | `screen_buffer::alternate_active()` 派生 | 无独立模式位；set/reset 是动作，查询读屏幕状态 |
| 2004 | 终端输入模式状态 `bracketed_paste` | 粘贴路径读取 |
| 2026 | 渲染设置 `synchronized_output` | 主机 renderer / ConPTY 输出等待读取 |
| 2027 | 会话文本测量配置派生 | 永久状态，无模式位 |
| 9001 | 终端输入模式状态 `win32_input` | 应用可见输入模式；ConPTY 传输状态单独在 Surface |

补充规则：

- 1004 的 ConPTY 传输状态（终端焦点上报是否保持开启）不属于共享 mode state，只属于 `conpty_console_surface`。
- 9001 的 ConPTY 传输状态（终端 Win32 输入协议是否保持开启）不属于共享 mode state，只属于 `conpty_console_surface`。
- `ENABLE_MOUSE_INPUT`、`ENABLE_WINDOW_INPUT` 等控制台输入模式位不属于 private mode state。
- 输入模式和输出模式中的公开控制台 API 位继续由 console API 状态拥有；只有 conhost 明确改变的 private mode 才能在 API 路径同步修改模式状态。
- 所有状态更新必须经过模式引擎或对应 canonical owner 的公开操作；不允许消费者直接修改一个与该模式重复的私有副本。

### 4.4 查询

- 主机模式：
  - 模式查询由模式引擎生成本地 DECRPM；
  - 响应通过主机 Surface 写入应用输入响应路径；
  - 临时模式返回 `1`/`2`，派生模式（47/1047/1049）按当前备用屏幕返回 `1`/`2`，动作模式（1048）返回 `0`，2027 按文本测量配置返回 `3`/`4`，不支持号返回 `0`。
- ConPTY 模式：
  - 查询不生成任何本地 DECRPM；
  - 原始查询由原始 VT relay 发给终端；
  - 终端的 DECRPM 响应作为一个终端响应进入应用输入路径。
- 所有从应用输出方向解析到的终端查询（包括模式查询、CPR/DA 等）都使用相同的原则：主机模式本地回答；ConPTY 模式转发、终端回答、本地不回答。corehost 自己发起的启动/光标请求（如果有）按各自请求的响应捕获规则处理，不属于应用查询转发。
- 查询不使用等待表/关联队列；终端的响应作为输入流返回，符合 conhost 的无匹配表行为。

### 4.5 复位元数据

- 目录为每个模式保存 DECSTR 和 RIS 结果类别；模式引擎不再扫描整个位图来清零。
- DECSTR/RIS 的显式动作（例如 1049 切换主屏幕、光标保存槽清理、1004/9001 重新声明）由模式引擎按 0005 的顺序执行。
- 对跨资源模式（1049、47/1047、1048、1004、9001、12、25、2027 等），复位通过 canonical owner 的操作完成，不直接写一个重复位。
- 目录中查询类别不是 `temporary` 的模式（derived/action/permanent）不由通用复位循环写位；它们的显式动作由模式引擎或对应子系统按 0005 处理。
- 默认值以 0005 为准；不复用旧的 2048 位清零循环。

## 5. Parser 契约

### 5.1 通用 private mode 命令

parser 不再为任何具体模式号生成专用消息。它统一产生 private mode 命令，包含：

- 操作：设置、复位、查询；
- 参数 span（最多 32 个已保存值）；
- 完整原始序列范围（供 ConPTY relay 使用）；
- 原始序列中已有的转义边界/消耗信息。

模式号只在模式引擎中解释。parser 必须能解析：

```text
CSI ? Pm1 ; Pm2 ; ... h
CSI ? Pm1 ; Pm2 ; ... l
CSI ? Pm $ p
```

模式号本身不能被 parser 当作特殊行为开关；`CSI ? 1 h` 是 DECCKM 命令，而不是 parser 的特殊“光标键消息”。

### 5.2 参数存储

- 使用 parser 自身的固定容量参数存储（32 项）和参数 span；不需要动态分配。
- 超过 32 项时继续消费输入并忽略后续参数；不得触发“整条序列变成文本”。
- 数值累积按 conhost 规则饱和到 65535，不进行未定义的整数溢出。
- 缺失参数使用 VT 默认参数规则；模式引擎按编号处理，不关心参数在原始输入中的书写形式。
- 参数 span 的生命周期到下一次 parser 解析为止；所有消费者必须在同一同步调用内完成处理，不得保存 span。
- 模式命令的结果不得把参数复制到队列或异步对象。

### 5.3 原始序列和注入点

- 每个解析结果都必须提供其原始输出范围，或等价的无损范围信息，使 ConPTY relay 能按顺序转发应用原始 VT 文本序列。
- 对可能产生 conhost 注入的序列，parser/模式引擎必须在同一个同步事务中提供有序的注入信息。需要重声明的点至少包括：
  - 应用复位 1004：原始关闭序列之后追加 `CSI ? 1004 h`；
  - 应用复位 9001：原始关闭序列之后追加 `CSI ? 9001 h`；
  - RIS：原始序列之后追加 `CSI ? 1004 h` 和 `CSI ? 9001 h`。
- 注入信息不得通过新增队列传递；它是当前解析结果的一部分，或由模式引擎以固定大小的 post-action 结果返回。
- 跨写入拆分的控制序列必须保持原始序列顺序；parser 的 partial state 不产生额外模式命令，未完成部分不得提前解释。

### 5.4 parser 不再做语义特判

需要删除的 parser 语义：

- 模式 1/3/12/25/1049 的专用消息；
- 模式专用 payload 字段和 4 项数组；
- 模式参数溢出时把序列当作普通文本的行为；
- 任何按模式号改变 parser 控制流的分支。

parser 只保留语法、中间字节、private marker、操作类型和原始范围。

## 6. 模式引擎与事务

### 6.1 模式来源

模式变更必须标明来源，来源影响 Surface 行为，不影响本地语义：

```text
mode_source:
  application_vt   应用 VT 序列
  console_api      控制台 API 改变公开模式
```

DECSTR/RIS 由模式引擎的显式 reset 路径处理，不伪装成普通 API 或单条应用模式命令。

### 6.2 事务顺序

一个模式命令在持有控制台锁的同一事务中执行：

1. parser 给出模式命令和原始范围；
2. 模式引擎按参数顺序读取目录；
3. 对每个已保存参数：
   - 查询：计算本地状态，交给 Surface 的查询处理；
   - set/reset：执行本地语义，更新 canonical owner；
   - application_vt 来源不立即触发通用终端模式输出；原始序列由 relay 输出；
   - console_api 来源调用 Surface 的 API 同步操作；
4. 应用 VT 来源在原始序列输出后执行固定大小 post-action（1004/9001/RIS 重新声明）；
5. Surface 承担本次事务的终端输出，并更新其终端 shadow/进度；
6. 事务结束后才允许下一个控制台操作继续。

应用模式序列中多个参数按参数顺序执行；本地副作用按 0005 的规定发生。post-action 在原始序列整体输出后执行，保证注入顺序与 conhost 一致。

### 6.3 本地语义统一

- 所有模式共用一个本地语义实现，不能为 host 和 ConPTY 各写一份。
- 本地语义由 `switch (private_mode)` 的穷举分支完成；不支持的编号在进入分支前返回“无目录项”。
- switch 的 `default` 只用于内部不变量断言，不用于处理合法未知模式；合法未知模式在目录查找阶段已过滤。
- `assert` 用于内部状态不变量：
  - 目录返回的模式必须是合法枚举；
  - 内部 API 调用只能传入目录中存在的模式；
  - 模式效果必须操作该模式的 canonical owner；
  - 应用 VT 结果必须有有效的原始范围；
  - Surface 的 post-action 只能来自当前模式事务。
- 对协议输入中的未知模式、非法参数、缺少参数、过长参数不 assert，按 0005 的输入行为处理。

### 6.4 Surface 调用接口

Surface 是编译期模板类型；模式引擎不通过虚函数、函数指针或回调调用它。Surface 提供编译期可解析的具体方法，建议职责如下：

| 操作 | host_console_surface | conpty_console_surface |
|---|---|---|
| 应用原始 VT 转发 | 无操作 | 同顺序输出原始 VT，并处理 conhost 注入 |
| 应用模式 post-action | 无操作 | 输出 1004/9001/RIS 重新声明 |
| 终端查询分发 | 本地生成响应到输入通道 | 不生成响应，原始查询已转发 |
| API 模式同步 | 无操作 | 输出 conhost 对应 API 模式序列 |
| reset 后处理 | 无操作 | 重新声明输入传输模式 |
| session start/stop | 无操作 | 发送/关闭 1004/9001 等启动/退出序列 |

本地语义不依据 Surface 类型分支；Surface 只承担环境副作用。

### 6.5 Console API 同步

控制台 API 改变模式时，console API 适配器调用模式引擎/ Surface 的明确 API 同步操作，不把 API 状态伪装成 VT 参数：

- 输出模式自动换行 ↔ 模式 7：按 conhost 行为同步本地状态和终端 `CSI ? 7 h/l`。
- 光标可见性 API ↔ 模式 25：同步 cursor 状态和终端 `CSI ? 25 h/l`。
- 鼠标输入控制台模式：与 private mouse mode 分开，详见第 9 节和 0005。
- 1004 不从 `ENABLE_WINDOW_INPUT` 映射；1004 和 9001 的终端传输重声明由 ConPTY Surface 单独管理。
- 控制台 API 不得因为“方便”而直接修改 canonical private mode 状态；任何需要同步的 API 必须使用 conhost 对应的显式映射。

## 7. Surface 与隔离

### 7.1 为什么使用模板而不是虚接口

模式引擎需要在 host 和 ConPTY 下产生不同的副作用，但本地模式语义必须完全一致。模板 Surface 满足：

- 调用在编译期确定，无虚函数、无 late binding；
- host 编译实例不包含 ConPTY terminal stream/shadow 代码；
- ConPTY 编译实例不包含 host 窗口输入/渲染代码；
- Surface 方法可内联，不产生调用间接层；
- 两个环境共享同一模式目录、parser 命令、状态和本地语义。

不使用“模式处理器基类 + 派生类”，不使用 `std::variant` 作为运行期模式策略，不使用回调表。

### 7.2 主机 Surface 的边界

`host_console_surface` 持有：

- 应用查询响应的输入通道引用；
- 主机输入/窗口路径所需的运行时装配引用（若由输入适配器使用）；
- 不持有 terminal writer、vt_out、终端 shadow、1004/9001 传输状态。

主机宿主没有外部终端：

- 应用 VT 不转发到任何终端；
- 查询由主机本地回答；
- 模式本地效果更新渲染/输入状态；
- 不产生 ConPTY 专用启动/退出/重声明序列。

### 7.3 ConPTY Surface 的边界

`conpty_console_surface` 持有：

- 有序终端输出路径和已有 writer 线程；
- 终端 shadow/progress/serialization 状态；
- ConPTY 输入传输状态：
  - 终端 1004 焦点上报是否保持开启；
  - 终端 9001 Win32 输入协议是否保持开启。
- 不持有主机窗口、主机 renderer 或主机焦点生成器。

ConPTY Surface：

- 转发应用原始 VT 和终端查询；
- 不本地回答查询；
- 在应用复位后插入 1004/9001 重声明；
- 在控制台 API 改变公开模式时输出 conhost 对应序列；
- 在启动/停止时发送/关闭终端输入协议；
- 更新终端 shadow，避免原始 VT 和最终状态序列重复。

### 7.4 共享与隔离规则

- **共享**：模式目录、模式枚举、模式状态、本地语义、parser 命令、模式查询判定、输入 mode state、共享输入 codec。
- **隔离**：查询回答目的地、原始 VT 转发、终端 transport 状态、终端 shadow、主机 renderer、主机输入来源、API 向终端同步的序列。
- 禁止在模式引擎内部检查“当前是否 ConPTY”；需要环境差异时调用 Surface 方法。
- 禁止在共享模式状态中存放终端 transport 状态。
- 禁止主机渲染器代码依赖 ConPTY Surface；禁止 ConPTY Surface 依赖主机窗口代码。
- 两个 Surface 不存在共同的可变基类或全局环境对象。

### 7.5 装配

建议的模板传播方向：

```text
conpty_app
  -> conpty_console_surface
  -> vt_output_processor<conpty_console_surface>
  -> console_api<conpty_console_surface>
  -> console_kernel_ingress<conpty_console_surface>
  -> console_session<..., conpty_console_surface>

real_window_app
  -> host_console_surface
  -> vt_output_processor<host_console_surface>
  -> console_api<host_console_surface>
  -> console_kernel_ingress<host_console_surface>
  -> console_session<..., host_console_surface>
```

- Surface 实例由 app/session 在控制台状态和输出资源就绪后创建，并以引用传给 processor。
- processor 生命周期覆盖 console API、kernel ingress 和输出路径。
- 模板参数只影响编译期选定代码；不存在运行期 type tag。
- 测试可以直接构造测试 Surface 或对应的 Host/ConPTY Surface；不需要全局环境开关。

## 8. 统一 VT 输出处理器

### 8.1 单一 parser 状态

当前两套输出 parser：

- console API 对 `WriteConsole`/`WriteConsoleOutput` 的 VT 文本处理；
- ConPTY kernel ingress 对原始写入的 VT 文本处理。

设计统一为一个 `vt_output_processor<Surface>`：

- 每个 console session 只有一个 parser 和 apply 流程。
- console API 写文本时调用 processor 的 VT 输出入口。
- kernel ingress 原始输出调用同一个入口。
- 两条入口之间共享 parser 的未完成序列状态；跨写入的控制序列不会被错误拆分。
- processor 是同步对象，不拥有线程和队列。

### 8.2 处理顺序

每个输入块的处理顺序：

1. 解析器按输入顺序产生结果；
2. 本地应用结果，包括模式引擎、屏幕/光标、图像和查询状态；
3. ConPTY Surface 按原始 VT 序列顺序转发应用 VT，并处理 conhost 注入；
4. Surface 更新终端 shadow/progress；
5. 非 ConPTY Surface 在第 3～4 步为无操作。

对查询：

- Host Surface 生成本地响应并写入应用输入响应路径；
- ConPTY Surface 不响应；原始查询已由 relay 转发；终端响应经输入路径返回应用。

对 reset：

- DECSTR/RIS 的本地状态按模式引擎执行；
- ConPTY Surface 在原始 RIS 后执行 1004/9001 重声明；
- Host Surface 不产生终端序列。

### 8.3 原始 VT 与 ConPTY 输出顺序

ConPTY 终端输出必须满足：

- 应用原始 VT 的序列内容与顺序与输入一致；文本编码和 LF/CRLF 转换按 conhost 规则处理；
- 应用模式变化在终端看到原始序列的顺序上生效，注入在其后追加；
- API 模式序列、屏幕增量、标题/窗口可见性等输出与原始 VT 共享一个输出顺序；
- 不能先发送最终状态再回放原始模式序列，也不能吞掉中间模式变化。

实现要求：

- console API 驱动的屏幕/光标变化由现有屏幕序列化器按增量/全量生成；
- 应用 VT 驱动的变化由原始 relay 表示，序列化器不得重复生成同一变化；
- raw relay 和 API serializer 共用 ConPTY Surface 的同一个终端输出入口；
- 终端输出用一个单在途 frame 的 writer：
  - 前后两个输出请求不得并存为队列；
  - writer 线程只负责把已经组成的字节写给 vt_out；
  - 下一个需要输出的操作在上一 frame 完成前等待（背压）；
  - console lock 是输出顺序的同步点。
- terminal shadow 记录终端已收到的状态：
  - 原始 VT 成功转发后，processor 让 Surface 吸收本地解析结果，清掉该结果对应的屏幕、光标、模式、标题、窗口可见性等变更标记；
  - 无法由本地模式模型完全解释的未知终端序列会被转发，但不改变本地状态；terminal shadow 把受影响部分标记为未知。后续 API 驱动输出不得假定该部分已与本地同步，必须对自身改变的屏幕、光标和属性使用显式定位及显式属性操作；
  - 未知序列本身不触发 corehost 额外发明模式/查询序列或新的模式行为；终端看到的是原始序列及后续 API 操作实际产生的输出；
  - 原始模式/查询/屏幕更新不得再被 terminal_sink 的最终状态逻辑重复发送。
- `terminal_sink` 中按 2048 位扫描并发送固定模式白名单的逻辑全部移除。
- 终端屏幕序列化器不得根据最终 console state 间接编码私有模式状态（例如模式 7 的自动换行、模式 12 的光标闪烁、模式 25 的光标可见性）；这些模式的终端序列只能来自应用原始 VT relay 或 Surface 的 API 同步路径。光标形状等非私有模式序列仅在对应 API/序列来源发生时生成，不能因为模式 12 状态变化而重新编码。
- 主机模式不使用该 ConPTY 输出路径；主机 renderer 继续通过现有 damage/render 机制工作。

### 8.4 API 驱动输出

- 非 VT 的 console API 改变屏幕/光标后，屏幕序列化器在事务边界生成对应的 VT 输出。
- 模式 API 改变触发模式引擎的 API 同步入口，由 ConPTY Surface 在该事务内发序列。
- 在发出任何 API 模式序列或原始 VT 前，如果存在尚未输出的 API 屏幕变化，先完成/提交该变化，再继续，保证顺序。
- 同一事务内的多个 API 变化可以合并为一个屏幕增量 frame；跨事务不积压 frame。
- 不新增“API 输出队列”。

### 8.5 启动、退出和重声明

ConPTY Surface 的模式生命周期：

- 启动：
  - 发送 `CSI ? 1004 h`；
  - 发送 `CSI ? 9001 h`；
  - 保留现有的清屏、光标归位、可选 CPR 请求等非模式启动输出。
- 退出：
  - 在停止 terminal writer 之前发送 `CSI ? 1004 l` 和 `CSI ? 9001 l`。
- 应用复位：
  - 1004 关闭后追加 `CSI ? 1004 h`；
  - 9001 关闭后追加 `CSI ? 9001 h`；
  - RIS 后追加两者。
- 这些序列必须经过同一个 ConPTY 终端输出路径，不能被直接绕过输出路径的并发 `carrier.write` 插入。

### 8.6 终端查询和响应

- 所有从应用输出方向来的终端查询：
  - Host 模式由 corehost 本地产生响应并写入应用输入通道；
  - ConPTY 模式原样转发给终端，不在本地产生响应。
- 查询包括但不限于 DECRQM、CPR、DA、调色板查询等；不能只处理 private mode 查询。
- 终端的响应（包括 DECRPM）进入现有输入解析路径，作为终端响应文本交给应用。
- 输入解析器必须识别 `CSI ? Pm ; Ps $ y` 并确保它作为响应传递，不被错误解释为应用输入模式或普通文本。
- 不需要查询关联表；终端响应不依赖本地 pending query 队列。

## 9. 输入侧统一行为

### 9.1 共享输入状态

所有终端输入模式状态由共享 canonical mode state 提供；主机窗口和 ConPTY 终端输入只负责把各自来源的事件交给共享 codec/filter。

共享组件：

- 键盘编码/解码：DECCKM、DECANM/VT52、DECARM、DECNKM、DECBKM、Win32 输入模式。
- 鼠标 codec/过滤：1000/1002/1003 的跟踪粒度、1006 SGR 的编码、1007 的备用屏幕滚轮转换；1005 和默认 X10 鼠标编码不实现。
- 焦点策略：1004 与 VT 输入/非 VT 输入的焦点行为。
- 方括号粘贴策略：2004、VT 输入模式和配置。
- Win32 输入模式：9001 的应用可见状态与 ConPTY 传输状态分离。

### 9.2 主机输入

- 非 VT 输入模式：
  - 键盘/焦点/鼠标按 conhost 的控制台输入模式处理；
  - 焦点变化始终产生 `FOCUS_EVENT`，不受 1004 控制；
  - 鼠标事件由 `ENABLE_MOUSE_INPUT` 控制，私有鼠标跟踪模式不替代该条件；
  - 不因为私有模式 1000/1002/1003 单独启用就生成 Win32 `MOUSE_EVENT`。
- VT 输入模式：
  - 使用共享键盘编码器，按模式 1/2/8/66/67/9001 生成 VT 输入文本；
  - 焦点事件由 1004 决定是否产生 `CSI I/O`；
  - 鼠标编码使用共享鼠标 codec 和 1000/1002/1003/1006/1007 状态；模式 1005 不实现；
  - 方括号粘贴只在该模式和 2004 启用时包装。
- 主机输入适配器不持有模式状态副本，不自行维护 mouse/encoding/keyboard 状态。

### 9.3 ConPTY 输入

- 终端输入进入共享输入解析/过滤路径。
- 1000/1002/1003/1006/1007/2004 等状态与终端同步；模式 1005 不实现；解析器按这些状态过滤/转换输入。
- 焦点序列走共享焦点策略：终端焦点上报由 1004 传输状态保持，不代表本地应用 VT 模式；非 VT 输入产生 FocusEvent 记录，VT 输入由 1004 决定是否产生 `CSI I/O`。
- 9001 传输由 ConPTY Surface 保持；结构化 Win32 输入序列始终按解析器能力识别；应用可见 9001 状态单独维护。
- `ENABLE_MOUSE_INPUT` 与私有鼠标模式分开处理，见 9.4。

### 9.4 鼠标来源隔离

主机模式：

- 非 VT 输入：Win32 `MOUSE_EVENT` 由控制台输入模式 `ENABLE_MOUSE_INPUT` 控制；私有鼠标跟踪/编码模式不决定该事件是否生成。
- VT 输入：由私有鼠标跟踪模式、鼠标编码模式和坐标过滤生成/解释 VT 鼠标序列。
- 两条路径共享鼠标 codec，但选择逻辑由输入模式决定。

ConPTY 模式：

- 控制台输入模式 `ENABLE_MOUSE_INPUT` 变化时，按 conhost 行为向终端发送 `?1003;1006h/l`；该操作不反向改写私有模式 1003/1006 的状态。
- 私有鼠标模式由应用 VT 序列控制并原样转发给终端。
- 输入适配器同时读取控制台输入模式和私有模式，分别处理 Win32 信号与 VT 编码。
- 不把 `ENABLE_MOUSE_INPUT` 与 private mouse tracking 合并成单一布尔值。

### 9.5 焦点和 9001 的应用状态与传输状态

- 1004：
  - 应用可见模式：控制 VT 输入模式下的焦点序列生成。
  - ConPTY 传输状态：连接启动后保持终端焦点上报开启；应用复位时重新声明；用于保证终端继续提供焦点输入，与本地应用模式独立。
  - 非 VT 输入模式下焦点记录不受 1004 应用可见状态控制。
- 9001：
  - 应用可见模式：VT 输入编码选择。
  - ConPTY 传输状态：连接启动后保持终端 Win32 输入协议开启；应用复位时重新声明。
  - 传输状态不得由通用 mode state 或主机模式访问。
- 两个模式分别管理、分别查询、分别启动/退出/复位处理。

## 10. 复位、默认值和 API 同步

### 10.1 默认值和复位

- 默认值、DECSTR、RIS 以 0005 为准。
- 模式引擎的 reset 使用目录中的复位类别和显式动作；不扫描 2048 位、不复用旧的“全部清零再设置 7/12”实现。
- RIS 后的 ConPTY Surface 负责重新声明 1004/9001；Host Surface 无操作。
- 模式状态变化必须按 canonical owner 完成；cursor/screen/parser 的派生状态由对应 owner 修正。
- 复位本身不创建事件或队列；在控制台锁内同步完成。

### 10.2 API 同步和生命周期序列

| API 来源 | 本地状态 | ConPTY 终端输出 |
|---|---|---|
| 输出模式自动换行变化 | 模式 7 | `CSI ? 7 h/l` |
| 光标可见性 API | cursor visible（模式 25 查询来源） | `CSI ? 25 h/l` |
| `ENABLE_MOUSE_INPUT` 变化 | 控制台输入模式 | `CSI ? 1003;1006 h/l` |
| 应用复位 1004 | 本地 FocusEvent 状态 | 先透传 `l`，再 `CSI ? 1004 h` |
| 应用复位 9001 | 本地 Win32 输入状态 | 先透传 `l`，再 `CSI ? 9001 h` |
| RIS | 模式复位/清屏等 | 原始 RIS 后 `CSI ? 1004 h` `CSI ? 9001 h` |
| 启动/退出 | 无本地模式副作用 | 启动 1004/9001 h；退出 1004/9001 l |

- `ENABLE_WINDOW_INPUT` 不映射 1004。
- 鼠标 API 同步不修改 private mouse tracking/encoding 状态。
- 任何 API 同步序列都必须走 ConPTY Surface 的有序输出入口，禁止绕过输出路径直接写 vt_out。
- conhost 在切换/移除活动屏幕缓冲区时通过 `WriteScreenInfo` 重新同步 `?1049l/h`、屏幕内容、`?25` 光标可见性和 `?7` 自动换行。corehost 目前没有实现独立的 Win32 screen buffer API（`CreateConsoleScreenBuffer`/`SetConsoleActiveScreenBuffer`）；如果后续实现这些 API，必须复用同一个 Surface 和有序输出入口，并同步 `?1049`、`?25`、`?7`，不能另开一套模式输出路径。（不实现完整的CreateConsoleScreenBuffer）

## 11. 断言、诊断和日志

### 11.1 使用断言的不变量

以下问题属于内部程序错误，使用 `assert`：

- 目录查找返回了不存在的模式枚举；
- 模式引擎 switch 收到目录中不存在的模式；
- 内部调用要求支持的 Surface 操作却收到错误来源；
- 应用 VT 结果缺少原始范围，而 relay 需要输出；
- 模式查询结果不在 `0..4` 范围；
- 终端 stream 处于不可能的同时提交状态；
- terminal shadow 在成功吸收 raw 后仍保留不应存在的模式/屏幕重复标记；
- 只允许单线程进入的模式事务乱序嵌套；
- 内部 API 传入不支持的 private mode。

这些断言只在 Debug/检查构建生效；Release 不得保留内部诊断检查。

### 11.2 协议输入不是断言

以下属于正常输入，不得断言：

- 未知 private mode 编号；
- 超出 32 个的参数；
- 数值溢出（按 65535 饱和）；
- 查询不支持模式（返回 0）；
- 参数列表中的非法值；
- ConPTY 终端响应的未知/重复形式；
- parser 未完成序列。

这些情况按 0005 和协议规则处理。

### 11.3 日志

- 修复 bug 可以新增日志；修复后保留。
- 模式状态转换、终端同步、raw relay、查询路径可添加低开销诊断日志。
- 不在每个输入字符/每个模式查询参数的热路径重复做昂贵字符串构造。
- 不通过日志掩盖断言应发现的问题。

## 12. 性能要求

- 模式目录查找为 O(1) 的枚举查找/switch，禁止扫描 2048 位。
- 模式参数处理 O(参数数量)，最大 32；不为参数动态分配。
- 模式状态查询/更新 O(1)；不使用通用位图循环。
- 原始 VT relay 必须在既有输入缓冲上工作，不为每个解析结果分配堆对象。
- Surface 调用通过模板内联，不引入虚函数/函数指针。
- console API 屏幕输出使用现有增量/全量序列化，只序列化真正的 API 驱动变化；raw VT 已送达的部分不得重复生成。
- 不新增队列；终端写入使用单在途 frame 背压，避免无界内存增长。
- 需要基准验证：
  - 大量短模式序列；
  - 32 参数的长模式序列；
  - 原始 VT 与 console API 交替；
  - 慢终端背压；
  - 大屏幕/滚动输出；
  - 主机模式与 ConPTY 模式分别跑。
- 每个 bug 修复提交在 review 时必须对比根因修复前后的行为与性能，不得用跳过模式/跳过检查的快速路径换取通过。

### 12.1 raw relay 批量化正确性

- 一个 application VT 事务在持有 console lock 时完成，期间不会产生 API 驱动输出，因此 raw 字节可以在同一事务内合并写出。
- `begin_application_vt` 先 flush 之前的 API 屏幕输出，再持有 output lock 并清空 writer buffer；`append_application_vt` 按结果顺序追加 raw 字节，`append_private_mode` 在触发结果的 raw 字节之后立即追加重声明序列，`end_application_vt` 单次写 frame 并一次吸收本地输出增量。
- partial 结果只包含本次 parse 消费的字节；已消费字节立即进入 batch，未完成序列不在本地应用，后续结果补齐剩余字节，因此跨 API/原始写入的序列不会重复或乱序。
- LF 转换状态和 CR/LF 连续状态按事务保持；post-action 注入与后续 raw 结果的相对顺序不变。
- shadow 按事务结束时的最终状态更新：任一结果未建模或未知则保持 unknown；已建模的 RIS 清除 unknown；整批只调用一次 `take_output` 并清除一次屏幕 damage。
- 不新增队列或额外 frame；慢终端仍通过同一 output lock 形成背压。`TerminalSink.Backpressure` 回归覆盖阻塞和输出顺序。

### 12.2 当前性能验证

当前 Release 环境单次测量（记录值，不作为硬性阈值）：

| 场景 | 输出/输入量 | 耗时 | 吞吐 |
|---|---:|---:|---:|
| host `console_mode_bench` private-mode-dense | 2,097,469 UTF-16 chars | 13.978 ms | 286.207 MiB/s |
| ConPTY `private-mode-dense` | 2,149,724 bytes | 25.294 ms | 81.05 MiB/s |
| ConPTY `private-mode-api-alternate` | 530,917 bytes | 69.001 ms | 7.34 MiB/s |
| ConPTY `large-mixed-vt-cjk-output` | 25,230,110 bytes | 364.057 ms | 66.09 MiB/s |

基准入口：`console_mode_bench.exe`、`conpty_bench.exe --scenario private-mode-dense`、`conpty_bench.exe --scenario private-mode-api-alternate`、`conpty_bench.exe --scenario large-mixed-vt-cjk-output`。

## 13. 实现阶段

### 阶段 1：基础模式和 parser

- 建立模式枚举、目录、canonical state 和查询状态函数。
- 删除 mode-specific parser 消息和固定 4 项 payload。
- 实现 32 参数存储、private h/l 和 private query 的统一命令形式。
- 删除从 2048 位 bitset 推导模式的路径。
- 添加目录和 parser 的不变量断言/编译期检查。

### 阶段 2：统一输出处理器和模式引擎

- 引入 `vt_output_processor<Surface>`，合并 console API VT 路径与 kernel ingress 输出路径。
- 实现 `private_mode_engine<Surface>` 和 host/ConPTY 两个 Surface 类型。
- 把所有本地模式效应按 canonical owner 实现；先保留现有行为差距的标记。
- 把主机 query 回答和 ConPTY 原始查询转发分开。
- 删除旧的 `terminal_sink` 模式白名单/快照逻辑。
- 修改应用装配的模板参数传播。

### 阶段 3：主机模式行为

- 实现主机输入共享 codec、1004 焦点行为、鼠标来源分离、键盘模式、粘贴模式。
- 实现主机显示/光标/边距/页面/Sixel/synchronized output 的本地语义。
- 实现主机 query 路径。

### 阶段 4：ConPTY 行为

- 实现原始 VT relay、查询转发、1004/9001 启动/退出/重声明。
- 实现终端有序输出和 terminal shadow 吸收。
- 实现 1006 SGR 鼠标编码、1000/1002/1003 过滤、1007、2004；模式 1005 和默认 X10 鼠标编码不实现。
- 实现 Sixel 图像到终端的输出与模式 80 的传递。
- 实现所有 API 同步序列。

### 阶段 5：完整 0005 模式功能

- 补齐页面、同步输出（按当前决定不实现实际同步）、2027 永久查询等剩余语义。
- 每个欠缺模式单独实现、单独测试，不使用“暂不支持”的快速路径。

### 每次修复的复核

每个 bug 修复提交都必须重新审查，并记录：

- 根因是否真正修复，而不是在调用点绕过；
- 调用者的输入/状态假设是否成立，是否删除可证明多余的判断；
- 断言是否只保护内部不变量，协议输入是否仍按正常行为处理；
- Release 是否残留仅用于诊断内部错误的检查；
- 是否新增了不应存在的队列、虚调用、延迟绑定对象或重复状态；
- 性能是否变差；新增输出、扫描或同步点必须有依据；
- 主机模式和 ConPTY 模式是否分别回归；
- 原 bug 的复现测试是否加入，并覆盖多参数、未知模式或乱序等边界。

## 14. 测试计划

必须同时覆盖主机模式和 ConPTY 模式：

- Parser：
  - 1/3/12/25/1049 在多参数任意位置均执行；
  - 32 参数全部执行，第 33 个起忽略且序列正常消费；
  - 数值溢出饱和；
  - DECRQM 语法、首个参数规则、未知模式；
  - 原始范围包含每个结果的原文；
  - 跨写入拆分的控制序列；
  - 模式命令不产生普通文本。
- 模式引擎：
  - 目录查询、默认值、DECSTR/RIS、canonical owner 更新；
  - set/reset 顺序；
  - host/ConPTY Surface 行为隔离；
  - 查询 host 返回/ConPTY 不返回；
  - 未知/不支持模式返回 0 且无本地副作用。
- 主机模式：
  - 非 VT 输入焦点记录不依赖 1004；
  - VT 输入焦点序列受 1004 控制；
  - 键盘模式、鼠标模式、粘贴模式；
  - 47/1047/1048 备用屏幕切换、清空和光标保存语义；
  - 显示/页面/边距/Sixel 模式。
- ConPTY：
  - 原始 VT 原样转发，含未知模式和未知查询；
  - 查询不本地回答，终端响应回到应用；
  - 1004/9001 startup/exit/reassert；
  - 应用模式变化不重复输出；
  - API 模式序列顺序；
  - raw VT 与 API 输出交替顺序；
  - terminal shadow 吸收；未知序列后 API 输出使用显式定位/属性，不重复模式/查询序列；
  - 鼠标/焦点/粘贴/Win32 输入编码；
  - Sixel 图像传输。
- 性能：
  - 模式密集输入、长参数序列、慢终端背压、大屏幕输出。
- 回归：
  - 现有 92 个测试全部通过，并新增上述覆盖。

## 15. 文件/模块影响概览

- `libvtparser`：模式参数 span、32 参数、DECRQM 语法、原始范围、删除 mode-specific 消息。
- `libconsolestate`：模式枚举和 DEC private mode 数字常量（`dec_private_mode.hpp`）、模式目录/state/默认值/查询类别、canonical owner 字段。
- `libvtstate`：模式本地语义、模式引擎、删除旧 private mode bitset 处理。
- `libconsole`：统一 `vt_output_processor`、console API 模式同步、输入共享 codec、查询路径。
- `libcorepty`：ConPTY Surface、terminal stream/shadow、raw relay、启动/退出/重声明、输入适配。
- `libcorewindow`：Host Surface、主机输入/焦点/鼠标适配。
- `corehost` 入口：Surface 模板参数装配。
- 测试：parser/mode engine/主机/ConPTY/性能测试。

## 16. 实现进度（持续更新）

逐模式实现状态和支持能力汇总见 [0007-dec-private-mode-state.md](0007-dec-private-mode-state.md)。

当前实现：

- 模式目录、32 参数上限、多参数逐项执行和 DECRQM 查询已落地。
- `console_api`、`console_kernel_ingress`、`console_session`、server ingress 和 frame pump 已按编译期 Surface 模板化；host 装配 `host_console_surface`，ConPTY 装配 `conpty_console_surface`。
- host 查询本地回答；ConPTY 查询转发且不本地生成响应；query 检测和响应构造由共享 helper 处理。
- 应用 private mode、DECSCUSR、DECSTR、RIS、未知序列已按写入顺序转发；1004/9001 的启动、退出、复位后重声明和 RIS 重声明已实现。
- Console API 的 7、25、`ENABLE_MOUSE_INPUT`（`?1003;1006`）和 1049 同步已接入同一 Surface 输出入口。
- 原始 VT/API 模式序列写入前会 flush 之前的 API 屏幕输出；generated frame、raw VT 和 API 模式序列共用终端输出顺序。
- `terminal_sink` 的最终状态模式白名单、模式快照、光标可见性/形状合成及其输出标志已移除。
- 主机焦点事件与 VT 焦点序列按 1004 分离；`ENABLE_WINDOW_INPUT` 不再映射 1004。
- 主机窗口粘贴只在 VT 输入、模式 2004 和配置共同满足时包装，并处理 ESC 跳过、VT 输入下 LF→CR 和 CRLF 过滤。
- ConPTY 鼠标输入按 VT 输入位原样透传或转换；非 VT 输入不再依赖私有跟踪状态或备用屏幕分支。
- 主机 VT 鼠标输出已接入共享 codec：1000/1002/1003 跟踪过滤、1006 SGR 编码、水平滚轮、1002/1003 去重、1007 备用屏幕滚轮转换，以及 Shift/选区退让；模式 1005 和默认 X10 鼠标编码不实现；非 VT 输入严格由 `ENABLE_MOUSE_INPUT` 控制。
- 主机 VT 键盘输出已接入共享 codec：模式 1/2/8/67/9001；窗口事件携带 key down/key repeat/repeat count，并转发 WM_KEYUP/SYSKEYUP。模式 8 抑制重复；模式 67 采用 conhost 语义（设置=BS、复位=DEL、Ctrl 反转）；模式 9001 生成完整 Win32 输入序列。模式 66 按决定不支持应用键盘编码。
- ConPTY VT 输入模式下普通终端键序列原样透传；Win32 输入序列经同一键盘 codec 按本地 9001 和其他模式重新编码。
- 模式 2 已实现 ANSI/VT52 输出解析器语法切换、VT52 动作/识别序列、DECANM 字符集软复位，以及 ConPTY 的 VT52 序列透传。`console_kernel_ingress` 保留独立的输入 parser 和 raw buffer；应用输出由共享 `vt_output_processor` 持有 parser，并按 DECANM 切换 ANSI/VT52。
- 模式 5 已接入渲染器：全局反显与 SGR 反显位异或，模式变化触发全量重绘，且不修改屏幕数据。
- 模式 117 已接入擦除/空白填充路径：关闭保留当前颜色并清除修饰与超链接，启用使用默认属性/颜色。
- 模式 80 已接入 Sixel 放置：启用时整页左上角截断且不滚动，复位时按光标、滚动区域和左右边距放置；ConPTY 已转发 DCS/APC 图像序列。
- 模式 47/1047/1048 已按 corehost 扩展实现：47 切换备用屏幕且不保存/清空，1047 退出时清空备用屏幕且不保存光标，1048 为 DECSC/DECRC 动作模式；47/1047 查询备用屏幕状态，1048 查询返回 `0`。新增 `VtState.AlternateScreenModes` 覆盖本地状态、清空和光标保存语义。
- 模式 6 与 69 已实现：左右滚动边距和 DECSLRM；原点相对光标定位与边距约束；ICH/DCH/IL/DL/SU/SD、换行、索引和文本换行按水平边距裁剪；DECSET 69、DECSTR、RIS 清除边距并复位行显示方向；ConPTY 透传 DECSET 69 和 DECSLRM。
- 输出侧已合并到 `vt_output_processor<Surface>`：parser 为每个结果提供无损 `raw_output`；console API VTP 与 kernel 原始输出统一执行 flush、本地 apply、raw 转发和 shadow 吸收。ConPTY 转发全部应用 VT（文本、控制序列、查询、模式、图像和未知序列），LF 按 `DISABLE_NEWLINE_AUTO_RETURN` 做 conhost CRLF 翻译；terminal shadow 吸收已建模输出，未建模序列强制下一次 API 屏幕输出整屏显式重绘。
- raw relay 已按 application VT 事务批量化：`begin` 完成旧 API 输出 flush 并持有 output lock，`append` 追加 raw/partial/重声明序列，`end` 单次写入并一次吸收输出增量；顺序和正确性不变量见 12.1。
- ConPTY 查询通过编译期 `owns_terminal_queries=false` 走无响应构造路径；host 仍构造并投递本地响应。API 自动换行与模式 7 的规范状态更新集中到 `private_mode_engine`，已建模 RIS 清除 terminal shadow unknown。
- 模板参数显式化：Surface/Connection 不再使用默认模板实参，`console_api` 的 Surface 构造参数必须显式传入。必然存在的依赖改为引用存储，包括 `conpty_console_surface` 的 `pipe_carrier &`、`console_output` 和 `renderer_sync_input` 的 screen/state 引用、`render_viewport` 的 `console_state &`；仅可选或瞬态数据保留指针。
- `private_mode_engine<Surface>` 已由 `vt_output_processor` 持有，统一处理 private mode set/reset/query 和 console API 模式同步；console API 与 ingress 共用同一个 session 级 output processor。
- 验证覆盖：32 个存储参数按顺序执行且第 33 个参数被忽略；慢终端下 raw VT 写阻塞、第二次输出等待而非排队，且最终字节顺序正确；host 与 ConPTY 的 private-mode 密集、raw/API 交替和大屏输出基准已运行（见 12.2）。

已决定的排除项与验证状态：

- 模式 66 的应用键盘编码按当前决定不支持。模式 1005（UTF-8 鼠标编码）和默认 X10 鼠标编码不实现；ConPTY 输入解析按 conhost 当前状态机只处理 SGR。
- 模式 64 的更多页面按当前决定不实现（保留当前一个活动页和一个可见页的设计）；模式 2026 的实际同步按当前决定不实现，仅保留状态、查询和 ConPTY 转发。
- 独立 Win32 screen buffer API 按当前决定不实现完整的 `CreateConsoleScreenBuffer`；现有单 buffer 模型保留。

## 17. 结论

本设计的核心不是把两套环境写成两个模式处理器，而是：

- 用同一个模式目录、解析命令、状态和本地语义处理主机模式与 ConPTY 模式；
- 用编译期 Surface 把两套环境的输出、查询和传输差异物理隔离；
- 消除模式状态的重复副本和模式编号的散落判断；
- 为 ConPTY 提供原始 VT/查询透传与有序终端输出；
- 用断言保护内部不变量，不用 Release 内部诊断或队列掩盖问题；
- 以 0005 为唯一行为规范，逐模式实现并逐项测试。

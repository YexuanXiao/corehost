# 空格字符与空白 cell 约定

## 1. 空白相关概念的分层

项目中的“空格”不是一个单一概念。各层使用不同的唯一入口：

| 概念 | 唯一判断入口 | 适用场景 |
|---|---|---|
| 结构性空白 cell | `cell::is_blank()` | resize/reflow 的内容判断、结构性尾部空白裁剪 |
| 显式字符 cell | `cell::is_scalar()` / 字符值 | 字符内容，包括 ASCII 空白字符和其他 Unicode 空白字符 |
| Unicode 文本空白 | `corehost::is_white_space()` | word 判断、UIA/选择区文本裁剪、renderer 文本绘制 |
| ASCII 语法空白 | 各模块的 ASCII space/tab 规则 | 命令行、环境变量、配置 token、Console API alias |
| VT 协议字节 | 协议具名常量 | VT52 参数、CSI 中间字节、控制序列输出 |
| 显示空格 | `cell::text_unit()` 的返回值 | blank/background cell 的文本显示 |

这些概念不能合并成一个全局 `is_space()`。

- `cell::is_blank()` 回答“这个 cell 是否是结构性空白”；
- `is_white_space()` 回答“这个字符是否属于 Unicode White_Space”；
- `u' '` 在命令行和 VT 协议中表示 ASCII 协议/语法值，不表示 cell 没有内容；
- `cell::text_unit()` 是显示转换，不改变 cell 的内容分类。

## 2. Cell 空白模型

### 2.1 结构性空白与显式字符

| Cell 形态 | `is_blank()` | reflow 内容 | 显示 |
|---|---:|---:|---|
| `cell{}` / `cell::blank(...)` | true | false | `text_unit()` 返回 `u' '` |
| `cell::background(...)` | true | false | `text_unit()` 返回 `u' '` |
| continuation cell (`cell::tail`) | true | false | 由前一个宽 cell 占位 |
| `cell::scalar(u' ')` | false | true | `u' '` |
| 其他 scalar | false | true | 自身字符 |
| complex/grapheme | false | true | cluster 字符 |
| image | false | true | 由图片 fragment 表示 |

因此：

- blank/background cell 是结构性空白；
- 只有在输出字符串时， `cell::text_unit()` 为 blank/background cell 合成空格；
- 显式 ASCII 空格和 `U+3000` 都是 `scalar` cell，不能称为结构性 blank。

### 2.2 空白 cell 的表示

| 表示 | 适用场景 | 注意点 |
|---|---|---|
| `cell{}` | metadata 全为默认值的结构性空白 | 只适用于默认 style、无 hyperlink、无 flags |
| `cell::blank(style, hyperlink)` | 需要保留 style/hyperlink 的结构性空白 | 当前工厂不接收 flags |
| `cell::scalar(u' ')` | 显式写入的 ASCII 空格字符 | 保留 style、hyperlink、flags、width 和 scalar 类型 |
| `cell::background(...)` | 只保留背景的 cell | 与 blank 类型不同，不因 `is_blank()` 相同而合并 |

约束：

- `reset_cells()` 在默认 fill style 下使用 vector 默认初始化，生成等价于 `cell{}` 的 cell；非默认 fill style 使用 `cell::blank(fill_style)`；
- 清屏、宽字符修复、VT 擦除等结构性空白使用 blank cell，并保留原 style/hyperlink；
- 文本写入、`write_ascii_run()`、`fill_chars()`、`write_scalar()` 对显式空格保留 scalar 表示；
- `redraw_echo_line()` 的回显清理属于擦除，写入 `cell::blank(state_.default_style, state_.default_hyperlink)`。

## 3. Resize/reflow 规则

resize/reflow 只使用 `cell::is_blank()` 判断内容：

- blank/background cell 不参与内容；
- continuation cell 在扫描内容前跳过；
- 显式 ASCII 空格、`U+3000` 和其他 scalar 字符都参与内容；
- complex/grapheme 和 image 也参与内容。

因此：

- 宽度变化时，行尾显式空格会参与重排并计入 `used_columns`；
- 高度缩小时，只有完全由 blank/background cell 构成的尾部空行可以被裁剪；
- 含显式空格的行不会被当作空白行；
- resize/reflow 不检查内容是否是 ASCII 空白字符或者 Unicode 空白字符；
- 结构性空白裁剪仍保留，用于处理 blank/background cell 形成的尾随空位。

## 4. Unicode 文本空白策略

Unicode 文本空白统一使用 [whitespace.hpp](libscreen/whitespace.hpp) 的 `corehost::is_white_space()`。该函数按 Unicode White_Space 属性判断 25 个字符。

以下路径使用 `corehost::is_white_space()`：

| 路径 | 策略 |
|---|---|
| selection word 判断 | 所有 Unicode White_Space 都是 word 分隔符 |
| UIA 行文本 | 裁剪尾部所有 Unicode White_Space |
| 选择区复制 | 裁剪尾部所有 Unicode White_Space |
| renderer complex cell 判断 | Unicode White_Space 不进入 complex/shaping 路径 |
| renderer 文本绘制 | Unicode White_Space scalar 不绘制字形 |

Renderer 中仍先检查 `cell::is_blank()`；`is_white_space()` 只筛选非 blank cell 中的 Unicode 空白字符。宽字符宽度和 cell 布局仍由 screen buffer 决定，不依赖 renderer 的绘制判断。

## 5. 不按 Unicode 空白处理的位置

以下路径保持 ASCII 或协议语义：

| 路径 | 规则 |
|---|---|
| 命令行参数 | 仅 ASCII 空格/Tab 分隔 |
| 环境变量裁剪 | ASCII space/tab/CR/LF |
| 配置 token | ASCII space/tab |
| Console API alias | ASCII space 分隔命令名 |
| Console API 全屏 fill 历史清理 | 只有 ASCII `u' '` 填充满足优化条件 |
| VT 协议 | VT52 参数、CSI 中间字节、控制序列输出均为协议值，不是文本空白 |
| 显示格式 | 日志分隔符、标题换行替换、PowerShell 参数拼接 |

这些位置不使用 `is_white_space()`，否则会把 `U+3000`、NBSP 或行分隔符错误地当成命令行语法或协议字节。

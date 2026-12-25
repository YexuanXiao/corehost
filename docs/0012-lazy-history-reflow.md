# 按需历史重排（可见行优先 resize）设计与实现

本文描述按需历史重排的模型、边界和实现方式。所有历史/布局行号、窗口行列数和 `F` 都是整数；不使用小数行号或小数行数。实际显示滚动位置由整数 `F` 锚点加行内像素余量得到，不把余量写成小数历史行号。

## 1. 目标与范围

- main 可见时，UI 窗口宽度变化只重排可见窗口 `V` 涉及的历史逻辑行和构成 `M` 的尾部逻辑行；不可见的历史行可以继续保持旧宽度。
- main 可见时，`M` 在 resize 后必须全部为当前宽度。新 `M` 始终是重排后 `H+M` 序列的最后 `height` 行；尾部不足时向 H 尾部按完整逻辑行扩展，H 耗尽时剩余 M 补空白。alternate 激活时 main resize 延后，见第 4.3 节。
- main 可见时，`F` 是历史/显示窗口的整数行锚点：`F` 决定整数行窗口 `V`，实际显示顶部由 `F` 和 UI scroll residual 共同计算；`K` 只是渲染预取容量，不决定显示顶部，也不参与 UI resize 的旧 `V`。
- 非 UI resize 没有渲染窗口信息，立即全量重排 H；UI 宽度 resize 才执行部分历史重排。
- 渲染器只保留有界行窗口，不镜像完整历史，不拥有 H/M/F/K，也不触发历史布局修复。
- `F`、`V`、`K`、历史访问、alternate screen、generation/revision 和 page 复用都按以下约定实现。
- ConPTY/DefTerm 通常以 `scrollback_lines = 0` 构造，历史为空；本设计主要针对 corehost 自身窗口。历史为空时全量重排是空操作，不能据此判断惰性机制失效。
- 输出导致的自动滚动不是用户滚动：它不设置 K，不触发历史 resize 重排；锁定 F 的顶部在底部追加输出时保持，自由状态下的显示由正常输出路径改变。输出中的 VT resize 序列仍属于真实 resize。

## 2. 术语与不变量

### 2.1 术语

- `H`：历史行序列，位于 `M` 之前。
- `M`：当前 active page，始终是 `H+M` 总序列的最后 `height` 行；`height` 是当前可见行数。
- `V`：渲染器的显示视口，整数行范围。main 可见时，它就是 main 的显示窗口，由 `F` 直接决定：`F == 0` 时为 M，`F != 0` 时顶部为 `F - 1`，行数为 `height`；K 预取行不包含在 V 中。alternate active 时显示的是 alternate page，main 的 V/F 不参与 alternate page 的显示，alternate page 的可见区域按第 4.3 节处理。
- `F`：main 显示窗口顶部坐标，存放在 `screen_buffer` 中，所有屏幕缓冲区拥有者共享。`F == 0` 表示自由状态；`F != 0` 时窗口顶部为 `F - 1`。`F` 以历史最顶部为坐标基准，是 1-based 的“顶部行偏移 + 1”。
- `UI scroll residual`：`window_scroll_state` 保存的当前 F 行的行内像素余量（`0 .. row_height`）。它不是第二份 F；与 F 一起组成实际像素显示顶部，并用于渲染、滚动条、选中和 UIA 的位置计算。
- `K`：UI 拥有的预取状态 `K_active`，以及由 `F`/窗口大小和共享容量算法派生出的有界预取窗口。`K` 不是显示窗口。
- `逻辑行`：由 `wrap`/`wrapped` 标志连接的一组物理行；软换行续行不是新的逻辑行起点。
- `stale`：历史行的 `cells.size()` 不等于当前布局宽度。main 可见的 resize 后 `M` 不允许 stale；alternate 激活时 main 的 resize 延后。
- `历史访问`：读取历史行内容、单元格、flags、grapheme，或把历史行交给渲染、选择、UIA 等消费者。仅查询历史数量或滚动条长度不算历史访问。
- `用户滚动`：UI 对滚动位置的操作，包括滚轮、滚动条、滚动命令等。

### 2.2 不变量

1. `M` 是总序列最后 `height` 行；H 行数不足时补空白，不丢弃已有行。history limit 裁剪是唯一的删行策略。
2. main 可见时的显示窗口 `V`：
   - `F == 0`：`V = M`，顶部为 `history_size`，行数为 `height`。
   - `F != 0`：`V` 顶部为 `F - 1`，行数为 `height`。
   - `K_active` 为 true 时，整数行窗口顶部仍由 `F` 决定：F=0 为 M，F!=0 为 F-1；实际像素显示顶部再加上 residual；`K` 只决定预取窗口。
3. `F` 的有效值为 `0` 或 `1 .. history_size`；`F != 0` 时顶部 `F - 1` 必须在 H 内。`F = 0` 是自由哨兵；V 实际落在 M 时 F 必须为 0。
4. `F` 是权威数据，UI 可以在实际决定滚动距离时修改它，`screen_buffer` 在布局变化时维护它；显示、UI resize 的旧 `V`、renderer snapshot、滚动条等都由 `screen_buffer` 的 `F` 派生。
5. 宽度 stale 的最终判据是行的 `cells.size()`；全局 `history_stale_` 只是保守缓存标记，不代替逐行宽度判据，也不保存 stale 区间元数据。
6. 渲染器、选择、UIA 等消费者在读取 stale H 之前必须先完成布局修复；底层历史内容读取在 debug 断言当前宽度。
7. 历史布局变化必须通过 `history_layout_generation`、`history_reflow_generation`、行 revision、appended/trimmed counters 发布。
8. 渲染器不维护 H/M/F/K_active/滚动偏移/stale 的权威值，不解析 resize/scroll 消息，也不触发历史修复。
9. resize/reflow 不裁剪任何显式空格字符，包括 ASCII `U+0020` 和全角空格 `U+3000`；只允许裁剪只含 blank/background cell 的尾部空位。所有显式空格都计入内容和 `used_columns`。

## 3. F、V、K 与 UI 滚动

### 3.1 F 的存储和坐标

- `F` 存放在 `screen_buffer::history_lock_top_`，沿用现有缓冲区锁；所有屏幕缓冲区拥有者都可以在必要布局操作中更新它。F、H/M 行数和 layout generation 的修改必须在同一 console/screen_buffer 锁与发布协议下完成；外部滚动条/UIA 回调先获取锁，内部已持锁路径使用 `*_locked` 私有入口，避免重复加锁。
- `F` 与历史顶部绑定，不是距底部的距离。历史底部追加输出（未触发 history limit 裁剪）时 F 不变；锁定窗口不会因为底部新增行而漂移。
- `F` 本身不保存窗口行数；main 显示窗口行数始终是当前 `height`，UI resize 的旧 V 也使用同一个 `height`。
- UI 的部分宽度重排和完整历史修复使用逻辑行 marker 映射 F：
  - 旧 F 指向的逻辑行（`F - 1` 在旧 H 内）在新 H 中仍然存在时，新 F 指向该新逻辑行的首行坐标（`new_line_row + 1`）。
  - 旧 F 为 0、旧 F 指向 M、marker 映射不到原逻辑行、或新位置进入 M 时，F = 0。运行时 history limit 裁剪不遵循这条“删除即清 F”规则，见下面的裁剪规则。
  - 部分重排的 V 起点落在逻辑行中间时，F 指向的是包含该 V 的完整逻辑行首行，而不是保留旧的中间物理行号。
- 宽度重排前后 V 的行数保持 `height`；V 起点所在的逻辑行保持不变。V 起点在逻辑行中间时，重排后的 V 首行仍属于该逻辑行。
- 完整 H 修复（`ensure_history_layout`）即使改变了 H 的行数，也必须按上述 marker 保留同一逻辑行；不能因为 H 行数变化而把视口跳回顶部或底部。
- `F = 0` 是自由状态，此时显示 M；V 实际落入 M 时 F 必须为 0。在部分重排或完整修复的 marker 映射中，如果原逻辑行已不在新 H 或进入 M，F = 0；运行时 history limit 裁剪按下面的裁剪规则处理，不因删除旧行而重置 F。
- alternate screen 切回 main 时 F 必须清为 0，即使 H 行数没有变化。

history limit 裁剪规则：

- 运行时 `trim_history()`（输出、partial resize 收尾、显式设置 limit 等）从 H 顶部删除最老行，**不重置 F**。F 是相对历史顶部的整数行号：删除前缀行后 F 数值保持不变，显示内容会随之上移/变化，这是允许的内容变化。
- 若裁剪后 H 非空但 F 大于新的 H（例如显式降低 history limit），把 F clamp 到新的 H；若 H 被裁到空，F = 0。裁剪不会把有效的 F 换成 0。
- H 被裁到空只可能发生在 `history_limit == 0`（ConPTY/DefTerm 等）或显式把 limit 降到 0；正 limit 的裁剪不会清空非空 H。H 为空时没有任何行可以 stale，因此 `history_stale_` 必须为 false；这是“空 H 没有 stale 行”的不变量，不是裁剪完成了重排。正 limit 裁剪且 H 非空时 stale 标记保持不变；完整 H 重排后 stale 才被清除。
- 完整 H 修复内部的 `trim_reflow_history` 属于布局修复，不是上面的运行时 limit 裁剪；它仍用旧 F 的逻辑行 marker 决定 F：原逻辑行保留则映射，若被重排自身产生的 limit 裁剪掉或进入 M 则 F = 0。普通全量 `resize()` 没有 V，仍按第 4.2 节的 H 行数规则处理 F。
- 裁剪不改变 K 的显示语义；F 改变后由第 3.3 节的 UI 同步规则重建 UI 滚动状态。

### 3.2 main 显示窗口 V 与 UI 旧 V

main 可见时，显示窗口 V 永远由 F 直接给出：

- `F == 0`：`V = {history_size, height}`，即 M。
- `F != 0`：`V = {F - 1, height}`。
- `K_active` 不改变 V 的顶部或行数；K 只让渲染器额外预取 H 行。
- 显示窗口的整数行顶部由 `F` 给出；实际像素显示顶部由 `F` 和 UI scroll residual 计算（第 3.3 节）。UI 宽度 resize 使用的旧 V 仍只取 `F` 的整数行窗口。

UI 宽度 resize 使用的旧 V 是 resize 前的实际显示窗口：

- 从 `screen_buffer` 的 F 取得：`F = 0` 时为 M；`F != 0` 时为 `{F - 1, height}`。
- 不使用 K 预取窗口，不使用 K_active 改变 V。
- 来自 UI 的任何 resize（包括网格尺寸未变化的 resize）都禁用 K（`K_active = false`）。

### 3.3 UI 滚动状态与 F 传递

- `F` 只存储在 `screen_buffer::history_lock_top_`。`window_scroll_state` 不保存权威 F、绝对 `pixels` 或 `history_size`；它只保存当前 F 的行内像素余量、pending 请求、`K_active`、arrow 和边界状态。
- 每次 UI 操作，`real_window_app` 都在现有 console/screen_buffer 锁下把当前 screen F 和 history 传入 `window_render_model`/`window_scroll_state`。alternate active 时 UI 历史窗口使用 F=0；`UIA presented_scroll` 也在现有 console 锁下读取 screen F/history。F 的传递沿用现有锁，不引入异步通知或原子传输机制。
- UI 的平滑位置由 screen F、history、row_height 和行内余量生成：
  - F = 0：以 M 顶部为基准，余量表示显示顶部在 M 顶部上方的像素偏移；整数行窗口仍是 M。
  - F > 0：以 `(history - F + 1) * row_height - residual` 计算绝对位置，残差位于 `[0, row_height)`；F = history 是精确的一行边界，当前平滑位置使用该边界。
- 用户滚动请求按行差相对当前 F/residual 应用：wheel/rows/drag 先转成行差，再拆分整数行与小数行，整数行不混入 residual。只有用户滚动产生的位移变化才重新拆分出新的 F 和 residual；新 F 写回 `screen_buffer`。内容同步、外部 F 改变和 resize 不重新推导 F，只使用传入的 screen F；residual 保留，row_height 改变时 clamp 到新 `[0, row_height)`。
- 实际显示顶部使用上述像素位置：F=0 为 residual，F>0 为 `(history - F + 1) * row_height - residual`。`view_top` 由像素位置和 row_height 计算，renderer 的 content window、composition offset 和 overlay scrollbar 都使用小数 `view_top`；UI 滚动条、mouse selection 和 UIA 也使用同一像素位置。`F` 的整数行仍用于历史窗口、K 和 window-change 判断。
- `provide_scroll_snapshot()` 用 screen F/history 生成 renderer snapshot，同时携带平滑 `pixels` 和显式的 screen F（`history_lock_top`）；`interop::scroll_view_top(history, pixels, row_height)` 由 `pixels/row_height` 得到小数顶部。renderer worker 使用显式 F 比较 F/K 窗口，不从视口顶部反推 F；`current_row`/`scroll_row()` 等行级显示查询已不再存在。
- UI resize：screen_buffer 产生新的 screen F 后，UI 通过现有同步入口接收新 F；residual 保留，K 按第 3.4 节 reset。
- 非 UI 布局变化、历史裁剪、完整 H 修复和 alternate 切换产生的 screen F 改变，UI 在下一次 console frame 或滚动入口直接采用新 F；F=0 时 K 清为 false。唯一权威 F 始终在 screen_buffer 中，UI 每次操作直接接收 F。
- `history_size` 来自 screen_buffer，`row_height` 来自字体/DPI 度量；两者不是 F 的派生量，也不存储在 `window_scroll_state` 中。
- 用户滚动入口在更新滚动模型和发布 F/K 之前先修复 stale H；首次滚动进入历史时完成一次完整 H 修复，之后由 stale 标记避免重复全量修复。
- UI resize 或历史 layout generation 变化时清除虚拟/内核选区，避免旧行号失效。

### 3.4 K 预取窗口

- UI 只持久化 `K_active` 布尔量；K 的实际预取窗口每次由 screen F、显示窗口、共享容量算法和总行数派生，不逐帧存储。
- K_active 的规则：
  - 用户滚动结果 F != 0 且不在底部时，K_active 置为 true；滚到最底部、不能继续向下滚动时 reset 为 false。
  - 任何 UI resize 时 reset 为 false，即使网格行列数没有变化。
  - F = 0（外部取消 F、空历史、alternate reset 等）时 UI 把 K_active 清为 false；renderer 在 F=0 时也忽略 K_active 作为防御。
  - 外部 F 变为非 0 时，K_active 保持不变，但只在 `K_active => H current` 的不变量成立时有效。当前路径中：非 UI resize 已全量重排 H、完整 H 修复已使 H current、裁剪不产生新的 stale、用户滚动入口先 ensure、UI resize 直接 reset K；因此不存在 stale K。实现不逐窗扫描 stale，只用 debug 断言 `K_active => history_stale_ == false` 检查调用方不变量。
  - 普通输出、普通底部历史追加、滚动自由状态下的 F=0 本身不设置 K；内部 content/alternate reset 也不视为用户滚动。
- K 只是预取：F=0 时显示和 renderer 拉取都使用 M，K 不改变窗口；F!=0 且 K_active 时，K 只让渲染器额外拉取 F 周围的有界 H 行。
- K 窗口容量使用 `libinterop/window_geometry_calculations.hpp` 的共享算法，UI 和 renderer 使用同一结果：
  - `minimum = visible_rows + 2`，保证 K 窗口严格大于实际显示窗口并包含额外预取行。
  - 首选容量为 `visible_rows * 3 + 1`，再按调用方的行预算 clamp，且不低于 minimum。
  - 行预算由客户端宽度、`row_height`、内存预算和纹理高度上限共同计算。
  - F!=0 时以 `F - 1` 为 baseline：`margin = (capacity - visible_rows) / 2`，`top = clamp(F - 1 - margin, 0, max(0, total_rows - capacity))`，`rows = capacity`。
- K_active 的设置/重置本身不改变 UI 的 scroll residual、F 或当前滚动位置；它只改变 renderer 的预取容量和窗口。
- K_active 改变时 renderer 重建内容窗口和行缓存；K 窗口中的行在读取前也必须为当前宽度，若包含 stale H 则由历史拥有者先修复。
- K 窗口不参与 UI resize 的旧 V，也不参与显示顶部、滚动条顶部或 F 的计算。

## 4. H/M 分区与 resize

### 4.1 H/M 分区

- `M` 始终是总序列最后 `height` 行；高度变化时只重新划分 H/M：
  - 高度缩小：先裁掉 M 尾部只含 blank/background cell、且在最后内容/光标之后的空白行（保留 H；与宽度 reflow 的 trailing blank trim 一致）；显式空格字符（ASCII `U+0020`、全角 `U+3000` 及其他 scalar 空格）按内容处理，不参与裁剪；再让剩余的 M 顶部整行进入 H。这样顶部 prompt、欢迎信息等内容不会因为下方只含 blank cell 的空行而被推入 H，光标也不会落到空白 M。
  - 高度增大：从 H 尾部取回整行；H 不足时补空白。
- 宽度不变的 resize（同宽高度变化或同尺寸）走 repack 快路径：只移动 `row_block`、重新划分 H/M，不逐 cell 重排。
- 宽度不变的 repack 和普通非 UI `resize()` 都没有旧 V 输入：H 行数不变时保留旧 F，H 行数变化时 F 清为 0。
- main 可见时，宽度变化之后 M 必须全部为当前宽度，不保留 M stale；H 的 stale 只由逐行宽度决定。

### 4.2 resize 路径

- **UI 窗口 resize（main active）**
  - resize 前取得旧 V（第 3.2 节，F 派生、忽略 K）。
  - 清除选区。
  - 任何 UI resize 都禁用 K，即使网格行列数没有变化。
  - 宽度不变：repack，不重排 cell；F 按 4.1 的 H 行数规则处理。
  - 宽度变化：调用部分历史重排（第 5 节），传入旧 V；M 始终重建；F 由部分重排的 V 逻辑行 marker 决定。
  - 完成后 UI 通过现有同步入口接收新的 screen F；scroll residual 保留，K 因 resize 被 reset。
- **非 UI resize（main active）**
  - 没有渲染窗口信息，不能执行基于 V 的部分历史重排，立即全量重排 H+M。
  - 新 M 取最后 `height` 行；尾部不足时按完整逻辑行向前扩展，H 耗尽时剩余 M 补空白。
  - 全量重排后 H 行数不变时保留旧 F，否则 F = 0。
  - ConPTY/DefTerm 的历史为空时，全量重排是空操作。
- 输出中的 VT resize 序列按真实 resize 处理；输出滚动本身不是 resize，也不触发历史重排。

### 4.3 alternate screen

- alternate page 激活时，窗口 resize 只处理当前可见的 alternate page：
  - alternate page 不重排逻辑行，按底部/左侧固定做裁剪或补空：
    - 变高：顶部补空行。
    - 变矮：丢弃顶部行，保留底部行。
    - 变窄：裁切右侧列。
    - 变宽：右侧补空列。
  - cursor 随内容位置移动并 clamp 到新尺寸。
  - 使用 `page::resize_preserve_bottom` 原地完成，不创建临时 page。
- main page 的可见行和历史延后处理；alternate 激活期间多次 resize 只保留最终的 main 目标尺寸和填充样式，不逐次重排 main。
- alternate active 时 renderer 绘制 alternate page；main 的 F/K 窗口不参与当前显示。
- alternate 激活期间读取 stale H 时，只按 main 的几何尺寸修复 main/H；不改变当前可见 alternate page、cursor、显示宽度和 F 的裁剪与保留规则。
- 每次切回 main：
  - 先把 F 清为 0。
  - 应用延后的 main resize：按当前 main 的旧可见 M 行重排，重建 M，并保持 M 为最后 `height` 行。
  - main 历史中未被可见范围覆盖的行继续保持 stale。
- alternate 切换/resize 清除选区；alternate active 期间 K 不用于显示；任何 UI resize 均禁用 K。

## 5. 部分历史重排算法

输入：旧 H、旧 M、旧 V（UI 显示窗口）和目标宽度/高度。整个宽度重排只构造**一个新的 `bizwen::deque<row_block>`**，最终在其中组装 H+M 序列并切出 M。

### 5.1 尾部段与 M

1. `old_total = |H_old| + |M_old|`。
2. `tail_start = logical_line_start(|H_old|)`，允许包含跨 H/M 边界的逻辑行前缀。
3. 将 `[tail_start, old_total)` 按完整逻辑行重排到 deque 尾部。
4. 若当前尾部累计行数小于 `height` 且 `tail_start > 0`，每次向前定位一个完整逻辑行起点并重排，直到能构成 `height` 行或到达历史顶部。
5. 新 M 是尾部累计行数的最后 `height` 行；超出的较旧尾行留在 H；H 耗尽时 M 剩余行补空白。
6. 尾部扩展按逻辑行向上进行，不把软换行续行当作新的逻辑行起点；同一旧源行不重复 reflow。

### 5.2 V 段

1. 只有旧 V 的起点在 H 内时才做独立 V 段；V 起点在 M 时不重排 H 的 V 段。
2. `v_group_start = logical_line_start(V.top)`。
3. 若 `v_group_start >= tail_start`，V 已落在尾部段内，不重复重排。
4. 否则从 `v_group_start` 开始按完整逻辑行重排，直到从 V 起点累计不少于 `max(|V|, height)` 行或到达 `tail_start`。
5. V 段之后、`tail_start` 之前的 H 不重排，继续保持 stale。
6. V 段的逻辑行可以跨越 M/H 边界；V 与尾部段重叠时合并处理。

### 5.3 组装、M 与 F

- 最终 H 的顺序为：stale 前缀、V 段、stale 中间段、尾部段的 H 行。
- 新 M 是尾部段的最后 `height` 行；最终完整序列是 `H + M`。
- 最终序列的 H 行和 M 行通过同一个 deque 的头/尾移动完成；前缀和中间 stale 行只移动 row header，不复制 cell。
- F 的 V 逻辑行 marker 从旧 V 的逻辑行首行开始跟踪。最终 F：
  - V 起点在旧 H，且新逻辑行首行仍在新 H 内：F = 新逻辑行首行 + 1。
  - V 起点在 M、或新位置进入 M：F = 0。
- 部分重排结束后的 limit 裁剪按第 3.1 节的 `trim_history` 规则执行：不因裁剪本身重置 F；若裁剪后 H 非空且 F 超出新 H 则 clamp，H 被裁空则 F = 0，裁剪可能改变当前显示内容。
- `history_layout_generation` 和 `history_reflow_generation` 在部分重排时递增；cursor 映射到重排后的行，无法映射时 clamp 到新尺寸。
- 宽度变化后，若旧 H 中存在未重排的行，`history_stale_ = true`；全部 H 已重排或 H 为空时为 false。逐行 stale 仍由 `cells.size()` 判定。
- 宽度不变不进入本算法，使用 repack 快路径。

### 5.4 全量 resize 与完整 H 修复

- 普通全量 `resize()`：整个 H+M 一起重排，新 M 取最后 `height` 行；H/M 跨逻辑行、尾部不足时向前扩展、H 耗尽时补空白、history limit 裁剪都适用。
- 历史访问触发的完整 H 修复：重排整个 H+M，修复所有 stale H，保持 M 为最后 `height` 行；用旧 F 的逻辑行 marker 映射新 F，即使 H 行数变化也保持同一逻辑行。
- 全量 resize 和完整 H 修复的宽度重排同样只使用一个新的 `bizwen::deque<row_block>` 和原地 page 安装，不为 H 创建额外多行容器。

## 6. 历史访问与完整 H 修复

历史内容读取必须先建立当前布局，不能用旧行号定位后再依赖底层隐式重排。

### 6.1 触发规则

必须触发完整 H 修复的入口：

- UIA document snapshot、UIA selection、选择文本复制、word selection 等选择/可访问性读取。
- 真正的 Quick Edit 选择操作：左键按下、左键抬起、拖动；这些操作在实际处理选择前修复 stale H。
- 用户滚动：滚轮、滚动条拖动、行滚动、跳转行、scroll repeat；在更新滚动模型和发布 F/K 之前修复 stale H。
- selection auto-scroll timer 仅在 `auto_scroll_active()` 为真时修复 stale H。
- UI 窗口 resize 后，若 renderer 的有界历史窗口实际包含 stale 行，先修复；只覆盖当前行或 M 时保持 lazy。
- 其他实际读取历史内容、把历史行交给渲染/选择/UIA 的拥有者入口。

不得触发完整 H 修复的入口：

- Quick Edit 的鼠标 hover、未按下的 moved 事件。
- cursor blink timer 或与历史无关的 timer。
- 普通输出、输出滚动、只查询历史数量/滚动条长度。
- renderer 预取窗口只覆盖当前宽度行，或完全不覆盖 H 时。
- 仅因为宽度变化而需要等待懒修复的隐藏 H 行，在没有内容访问前不主动全量重排。

### 6.2 完整修复流程

- 触发入口调用 `ensure_history_layout_for_read_locked()`：
  1. 若没有 stale H，直接返回。
  2. 否则以整个 H 为范围执行完整 H 修复（不按 V/K 局部修复，因为不保存 stale 区间定位信息）。
  3. 同步滚动模型到 screen F，bump damage。
  4. 选择模块同步新的 `history_layout_generation`；布局变化导致虚拟/内核选区失效。
  5. 完整修复结束后所有 H 行均为当前宽度，`history_stale_ = false`。
- 完整修复使用旧 F 逻辑行 marker 映射 F；如果旧 F 对应行不在 H、被裁剪或进入 M，则 F = 0。修复改变了 H 行数也不得改变当前显示的逻辑行。
- 修复以逻辑行为单位，不能拆分 `wrap`/`wrapped` 组；重复的 ensure 在 stale 标记为 false 时不再重排。
- 窗口 resize 后的 renderer 窗口检查按窗口内实际行判断 stale，只有窗口包含 stale 行才触发完整修复；不按“窗口 top < history_size”粗判。
- selection 创建时记录 `history_layout_generation`，后续入口和 console 帧刷新比较 generation，变化即失效旧选区；UIA/读线程失效路径不调用 `KillTimer`，定时器在后续窗口线程 tick 自行停止。
- renderer 不负责 ensure；历史拥有者必须在 renderer 读取前提供当前布局。

## 7. 渲染器有界窗口与发布

- UI 不发布完整历史镜像；renderer 只保留有界行缓存和当前窗口。不采用共享不可变历史块作为 renderer 的并行数据源。
- main 可见时，provider 按以下规则给出 renderer 的有界历史窗口：
  - K_active 为 false（包括 F=0）：使用 `interop::scroll_display_window(F, history, residual, height)`，即 F 锚定的整数行窗口；residual>0 时额外包含一个部分可见行（F=0 为 history-1，F>0 为底部 extra row）。
  - F != 0 且 K_active 为 true：F 周围按共享容量算法导出的预取窗口（第 3.4 节），其容量必须覆盖小数视口的额外部分行。
- provider 的显示 snapshot 用 screen F 和 screen history 生成 history、平滑 pixels 和显式 screen F；`view_top` 由像素位置计算，实际显示顶部包含 UI scroll residual，K 不改变显示顶部；renderer worker 不从 pixels 反推 F，F 的整数行仍用于历史/K 窗口比较。
- renderer 的行缓存容量：K 关闭时保留 `N + 2` 的边界容量；K 开启时按共享预算容量保留；缓存中未被有效窗口覆盖的边界 slot 不强行拉取完整历史。
- renderer 通过虚拟行接口（`copy_virtual_row`/行快照）读取，不直接访问完整 H/M；滚动、K、F 或 generation 变化时重新拉取有界窗口。
- renderer 不处理 resize/scroll 消息，不维护滚动偏移和 K，不触发历史修复；它的 row cache/content window 只是本地缓存，由发布 generation 和行 revision 控制有效性。
- provider 只负责读取已经 current 的行；行是否 current 由历史拥有者在发布前保证。

## 8. Stale、generation、revision 与计数

- 行的 stale 事实是 `cells.size() != width_`；不保存 old_width，不单独保存每行 stale 标志，不保存 stale 区间。宽度恢复到旧值时，行因 `cells.size() == width_` 自然成为当前行，无需额外清除标记。
- `history_stale_` 是历史级保守标记，供 `history_has_stale_rows()` 快速判断是否可能还有 stale H；完整 reflow、清空、H 为空（例如 limit=0 或 limit 降到0，含 trim 到空）时清除；部分宽度重排未覆盖全部 H 时置 true；宽度不变时保持不变；正 limit 的普通裁剪在 H 仍非空时不改变它。它不能替代逐行宽度断言。
- `history_layout_generation`：resize、部分重排、完整修复、历史 limit 裁剪、清空等改变历史布局的操作递增；普通底部输出追加和 `scroll_up` 把当前行移入历史不递增。
- `history_reflow_generation`：历史整体 reflow、部分重排、完整修复、清空时递增；普通底部 append 和 history trim 不递增。
- 行 revision：历史行插入或 reflow 替换时分配单调递增 revision；未被替换的旧历史行保留 revision。
- `history_appended_total_`、`history_trimmed_total_` 分别记录历史追加和裁剪计数。
- 选择模块和 renderer 使用这些发布信息；选择失效由 `history_layout_generation` 驱动，renderer 用 layout/reflow generation、trim counter 和行 revision 更新有界窗口。

## 9. 数据结构与实现约束

### 9.1 历史与 page

- H 使用 `bizwen::deque<row_block>`；历史规模可为几万行。
- M 是 `page`；`main_` 和 `alternate_` 的 page 对象在 `screen_buffer` 生命周期内复用。
- `resize`/reflow 不构造临时 page：
  - `page::install_rows` 从 reflow deque 尾部接管 active rows，按顶部对齐写回 page；底部不足补空白，并标记 dirty。
  - `page::reset` 原地清空并重设行列和填充样式。
  - `page::resize_preserve_bottom` 通过行首移位和宽度调整原地处理 alternate resize。
  - 只有构造 `screen_buffer` 时才创建 page 对象。
- H+M 宽度重排仍使用一个新的 `bizwen::deque<row_block>`；这是唯一的临时行容器。

### 9.2 重排代码约束

- 宽度重排的唯一临时行容器是一个 `bizwen::deque<row_block>`。
- 直接使用 `bizwen::deque<row_block>`；禁止 `using reflow_rows = ...` 之类的别名。
- 禁止原地 rotation，禁止在历史中段使用 `insert`/`erase` 实现重排；段的前后拼接通过同一个 deque 的头/尾整段移动完成。
- 禁止 reflow 实现中的 lambda，禁止引入中间结果 struct；结果通过参数和引用返回。
- 源行只向前扫描一次；不得为了 trailing 空白内容再次反向前扫同一源行，不得重复重排同一源行。
- 行在生成时完成 revision stamp，只含 blank/background cell 的 trailing 空行在当前逻辑行/段生成时就地裁剪；显式空格字符不裁剪，不得增加历史行二次扫描。
- reflow 相关新增/改写函数和 page 的 hot path 函数，其函数体（`{` 到 `}`）不超过 30 行。
- 内部不变量使用 `assert`：cursor 必须找到、内容行/段行范围、active rows 范围、current row 索引、history 行 revision 范围等。内部 bug 不靠 release fallback 掩盖。
- 合法运行时条件（宽字符在 1 列宽度下的退化、grapheme store 容量、用户滚动位置、空白补齐等）保留正常分支，不改成断言。
- `used_columns <= cells.size()` 用断言保证并直接消费。
- 历史行 revision 可通过 `history_row_revision()` 读取，避免测试为了取 revision 访问 stale cell；`history_line`/`copy_history_row` 对 stale 行的当前宽度断言保留。
- 共享 K 窗口容量算法放在 `libinterop/window_geometry_calculations.hpp`，UI 和 renderer 不得各自实现一套。

### 9.3 UI scroll state

- `window_scroll_state` 不保存 F、绝对 pixels、history_size 或 row_height；只保存 F 行内 residual、pending、K_active、arrow 和边界状态。它不能独立推导权威 F。
- 每次 UI 操作由 `real_window_app` 在现有 console/screen_buffer 锁下传入 screen F/history；显示、选择、UIA、滚动条和 renderer snapshot 都使用 `F + residual` 的像素位置。`F` 的整数行仍作为历史/K 锚点。
- UI 用户滚动输入按 wheel/rows/drag 的行差相对计算并拆分 F/residual，避免大绝对像素值和接近整行的 residual 发生浮点抵消；内容同步、resize 和外部 F 变化只把 screen F 传给 UI，UI 不独立推导 F。
- `UIA presented_scroll`、selection/scrollbar 的快照读取在现有 console 锁下获取 screen F/history；F 的线程边界沿用现有 console 锁。
- K_active 只有一个 UI 布尔量，窗口每次从 screen F/共享容量算法派生；K 的有效性依赖 `K_active => H current` 不变量，debug 构建用断言检查，release 不保留诊断分支。
- renderer scroll snapshot 显式携带 provider 传入的 screen F；renderer worker 直接使用该字段比较 F/K 窗口。
- 状态修改后的布局/选择失效通过 generation、row revision、selection generation 和既有 console 锁发布。

## 10. 性能与验收

### 10.1 性能目标

- UI 宽度 resize 不重排全部 H 的 cell；只重排 V 段和尾部逻辑行。stale 前缀/中间段以及最终 H 组装可能移动 O(H) 个 row header，但只移动 header，不复制 cell。
- 非 UI resize 没有可见 V，立即全量重排 H，代价为 O(H × width)；ConPTY/DefTerm 历史为 0 时为空操作。
- 宽度不变的 resize 只做 repack，不逐 cell 重排。
- renderer 只读取/复制 main 显示窗口或 K 预取窗口，不读取完整历史。
- 首次访问 stale H 时一次性完整修复；之后由 stale 标记避免重复全量修复。
- 正确性通过单元测试、计数/ generation/ revision 断言、Debug 断言和真实交互验证。

### 10.2 验收场景

- 部分宽度重排：V 起点在逻辑行中间、V 跨 H/M、V 在 M、M 尾部不足、M 跨越 H/M、H 耗尽补空、连续缩窄/变宽。
- 历史访问：UIA document snapshot、选择复制/拖拽、Quick Edit 点击、用户滚轮/滚动条、首次滚入 stale H、renderer 窗口覆盖 stale H。
- 非访问：Quick Edit hover、blink timer、普通输出和滚动条长度查询不触发完整 H 修复。
- F/K：F=0 与 F!=0、K 开关、UI resize 禁用 K、外部 F 改变时保留 residual/K、row_height 变化时 residual clamp、F=0 时清除 K、K active 时 H current 断言。
- 像素滚动：拖拽/高精度滚轮产生 residual 时，content window 使用小数 view_top；滚动条 thumb/命中、Quick Edit 鼠标行映射和 UIA percent 使用同一像素位置，输入停止后不自动吸附。
- alternate screen：多次 resize、main 延后、切回 main、alt 激活时修复 main H。
- 历史 limit 裁剪、generation/revision、cursor 映射、选择失效。
- 高度缩小：顶部 prompt/欢迎信息且下方只有 blank/background cell 空行时，尾部空白先被裁剪，内容与光标保持一致；显式空格字符（含 ASCII 和全角空格）不裁剪；完整内容缩小时仍将顶部整行移入 H；从底边单独缩小与右下角同时缩小宽高应走一致的 trailing blank 处理，避免欢迎信息在两种路径间进入/移出历史闪烁。

## 11. 模块职责

- `libscreen/screen_buffer`：H/M、F、逻辑行 reflow、page 原地安装、stale 标记、generation/revision、完整修复和 history limit。
- `libinterop/window_geometry_calculations`：跨模块的窗口/grid 几何、滚动位置和整数行窗口计算，以及 K 预取窗口容量和范围算法；`row_window` 类型也由该头文件提供。
- `libcorewindow`：UI scroll state（F 由外部每次传入，无权威 F/绝对 pixels）保存 residual 并为显示、滚动条、selection 和 UIA 生成像素位置；K_active、UI resize 的旧 V、历史访问前的 ensure、Quick Edit/timer 的访问门控、renderer/selection/UIA snapshot provider；不把 K 当成显示窗口。
- `libcoreui`：renderer 有界历史窗口、行缓存、显示快照消费者；content window 使用小数 view_top 做像素偏移，但不拥有权威布局和滚动状态。
- `libconsole`/`libvtstate`/`libcorepty`/选择/UIA：非 UI resize 的全量路径；选择/UIA/文本读取入口的 ensure 和 layout generation 失效通知。

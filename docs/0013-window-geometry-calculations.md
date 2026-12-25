# 窗口、显示区域与滚动几何计算

本文记录 screen buffer、UI 和 renderer 之间与窗口大小、显示区域、滚动位置、滚动窗口相关的变量、计算关系和更新规则。跨模块的无状态计算集中在 `libinterop/window_geometry_calculations.hpp`；模块自己的输入策略、状态和渲染策略仍留在各自模块。历史行重排和 `F`/`K` 的语义见 [0012-lazy-history-reflow.md](0012-lazy-history-reflow.md)。

## 1. 单位与坐标

- **client extent**：OS 窗口客户区大小，renderer 和 provider 使用物理像素；UI 的 `window_render_model` 在入口处用 `pixels_to_dip` 转为 DIP。
- **cell metrics**：`advance`、`ascent`、`descent`、`line_gap`。UI 使用 DIP 值，renderer 使用同一 metrics 的物理像素值。行高由共享的 `cell_line_height` 计算为 `ascent + descent + line_gap`。
- **grid extent**：screen buffer 的 `width`/`height`，即当前页面的列数/行数，类型为 `column_count`/`row_count`。
- **history**：历史行数 `H`。**F**：保存在 screen buffer 中的 main 显示锚点，类型为 `history_row_count`；`F == 0` 表示自由状态/`M`，`F != 0` 表示顶部历史行为 `F - 1`。
- **residual**：`window_scroll_state` 中的行内像素余量，属于 `[0, row_height)`，不包含 F 所表示的整数行。UI 中单位为 DIP。
- **pixels**：M 顶部以上的像素位置，UI 中单位为 DIP；`renderer_scroll_snapshot` 在 provider 边界把 pixels、residual、row_height 转为物理像素。它不是第二份 F。
- **view_top**：以历史顶部为原点的虚拟行坐标，允许小数；`H - pixels / row_height`。
- **scroll_row_from_bottom**：以 M 顶部/底部方向计量的虚拟行位置 `pixels / row_height`，供 UIA 等需要底部方向坐标的消费者使用。
- **V**：F 锚定的整数可见行窗口，offset 为 `scroll_anchor_top(F, H)`，行数为 `N = grid.height`。
- **display window**：实际像素显示覆盖的整数行窗口；`residual > 0` 时比 `V` 多一行部分可见行。
- **K**：预取状态 `k_active` 和按共享容量算法导出的有界历史行窗口。K 不改变显示顶部，不是 V，也不作为 F 的替代表示。
- **frame size**：renderer 看到的物理 client 大小；**content window** 是 renderer 内部的可滑动行环，拥有 `window_top`、`window_rows`、`offset_px` 等本地状态。

## 2. 计算关系

### 2.1 client、cell 与 grid

所有公式的输入单位必须一致；函数本身不隐式改变单位。`renderer_content_surface.hpp` 的 bucket 策略仍属于 renderer，但它调用共享的 inverse 关系。

```text
line_height          = ascent + descent + line_gap
content_width        = max(1, client_width - scrollbar_width)
columns              = max(1, floor(content_width / cell_advance))
rows                 = max(1, floor(client_height / line_height))

client_width_for_columns = columns * cell_advance + scrollbar_width
client_height_for_rows   = rows * line_height
```

- UI 的 `window_render_model::layout_for` 使用 `content_width_for_client`、`cell_line_height` 和 `grid_columns`/`grid_rows`；`cell_grid_layout` 只在这个结果上增加 UI 内部的 cell 坐标和 hit-test 映射。
- `window_app_calculations::initial_window_size` 使用同一 inverse 关系计算启动时需要的 client 大小，再交给窗口管理器处理 frame。
- renderer 的 content surface 宽度以当前列数的下一个边界为 bucket 上界：

```text
content_surface_width = clamp(ceil(client_width_for_columns(columns + 1, advance, bar_width)),
                              window_dimension_max)
```

- `client_width_for_columns`/`client_height_for_rows` 使用 `double` 计算，避免 renderer 在计算 bucket 边界时因 float 乘积舍入丢失像素；grid 计数仍使用 `render` 精度，保持 UI 实际分列语义。`client_extent_for_grid` 返回 DIP extent，供 UI 启动尺寸使用。

### 2.2 F、residual、pixels、view_top 与行窗口

```text
anchor_top(F, H)       = (F == 0) ? H : F - 1
pixels(F, H, residual, row_height)
                       = (F == 0) ? residual
                                  : (H - F + 1) * row_height - residual
view_top(H, pixels, row_height)
                       = H - pixels / row_height
row_from_bottom(pixels, row_height)
                       = pixels / row_height
total_rows(H, N)       = H + N

visible_window(F, H, N)
                       = [anchor_top(F, H), anchor_top(F, H) + N)

display_window(F, H, residual, N)
  residual == 0        : [anchor_top(F, H), N)
  residual > 0, F == 0 : [H - 1, N + 1)
  residual > 0, F > 0  : [F - 1, N + 1)
```

- `scroll_pixels` 的输入是 F、H、residual 和 row_height，输出 M 顶部以上的像素位置；F 与 history 的边界由断言保护。
- `view_top` 与实际显示相关；UI 滚动条、selection、renderer content window 和 overlay scrollbar 使用同一换算，不再各自维护 `history - pixels/row_height`。
- UIA 使用 `scroll_row_from_bottom`；这不是 view_top 的别名，不能用于从历史顶部定位。
- `display_window` 在 F=0 且 residual>0 时必须包含 `H-1` 历史行；F>0 时在底部多包含一行。K inactive 时 provider 必须发布这个窗口，否则部分可见行会由 renderer 读到缺失行。
- `scroll_total_rows(H, N)` 是虚拟行总数 `H + N`；滚动条、K 窗口/容量、selection 和 UIA 使用同一结果，避免各自重复 `history + visible_rows`。它保护 `virtual_row_count` 上界。
- 旧 snapshot 成员函数 `view_top()`、`visible_window()`、`display_window()` 已删除；`window_scroll_snapshot` 只保留跨线程传递所需的数据字段。

### 2.3 K 预取窗口

```text
minimum_rows = visible_rows + 2
capacity     = clamp(3 * visible_rows + 1, minimum_rows, max(max_rows, minimum_rows))

window_top
  baseline   = (F != 0) ? F - 1 : max(0, total_rows - visible_rows)
  margin     = (capacity - visible_rows) / 2
  desired    = max(0, baseline - margin)
  max_top    = max(0, total_rows - capacity)
  top        = min(desired, max_top)

max_rows:
  k_active  = shared retained-row budget from client width/row height/memory/texture limits
  otherwise = visible_rows + 2
```

`scroll_window_max_rows` 使用共享的内存预算和纹理高度上限；容量、对齐、K 窗口上界都由 `window_geometry_calculations.hpp` 计算。`k_active` 仍是 UI 状态：F=0、resized 或 return-to-bottom 时清除；用户滚动且不处于底部时设置。alternate 激活时 main 的显示窗口为 F=0、residual=0。

### 2.4 Renderer content window 与 content surface

以下状态属于 renderer 内部，不搬到 libinterop，但使用上面的共享输入：

- `renderer_content_window::configure` 用 `scroll_window_rows` 设定 `window_rows` 和 `margin_rows = (window_rows - N) / 2`。
- `update_on_layout` 在 K active 时把 `scroll_window_max_rows` 作为容量预算；否则使用 `N + 2` 的边界容量。
- `window_top` 由 renderer 的 rebase/slide 策略维护；`offset_px = ceil((view_top - window_top) * row_height)`。
- `surface_height_px = ceil(window_rows * row_height) + 2`。
- `window_scroll_snapshot.view_top` 的计算移入 `scroll_view_top`；renderer worker 不从 pixels 反推 F，F 比较仍用显式 `history_lock_top`。
- content surface 的列 bucket 计算仍由 renderer 的 `content_surface_width_for_columns` 完成；其客户端列宽关系来自共享的 `client_width_for_columns`。

### 2.5 Scrollbar 几何

scrollbar 的 track/thumb/travel 计算只由 `libscrollbar` 拥有，UI 和 renderer 使用同一个 `scrollbar::compute`。UI 使用 DIP 的 client 高度和 `scrollbar::track_inset`，renderer 使用物理高度和 `scrollbar::track_inset * scale`。

- UI 滚动条 top 为 `scroll_view_top`；renderer overlay scrollbar 使用同一 `view_top`。
- `window_scroll_state` 的拖拽行差按 `drag_pixels * H / travel` 计算，其中 `travel = track_height - thumb_height` 必须来自 `scrollbar::compute`。
- 修复了旧实现的 `client_height - 48` 与 `scrollbar::track_inset`（26，即 `height - 52`）不一致问题；拖拽和 thumb 现在使用同一几何。

## 3. 更新规则

### 3.1 窗口大小/DPI

1. `real_window_app` 接收物理 client extent，`window_render_model::update_viewport` 在模型锁内转成 DIP 并更新 client size。
2. `window_render_model::layout_for` 用共享 grid 函数计算列/行；screen buffer 接受新 grid extent。
3. `window_scroll_state::update_on_frame(..., resized=true)` 保留 F、clamp residual，并清除 `k_active`；grid 变化导致显示窗口变化时，UI 重新发布 provider 的 history window。
4. renderer 从 view 接收 frame columns/rows 和物理 client size；`update_frame_metrics` 用 `cell_line_height` 校验行高；frame size 变化只更新 composition clip 时尽量保持 content surface bucket 不变。
5. 初始窗口尺寸由 `initial_window_size` 按 grid inverse 计算 client，再应用窗口 frame；它不参与运行中的滚动态。

### 3.2 用户滚动

1. UI 把 wheel/drag/row 请求交给 `window_scroll_state`；只有用户滚动改变位置，内容同步和外部 F 变化不重新推导 F。
2. `update_on_frame` 按 F/residual 行差更新 F 和 residual，返回新的 screen F；调用者把 F 写回 `screen_buffer`。`k_active` 按用户滚动、F 和底部状态更新。
3. `window_render_model::scroll_snapshot`/`renderer_scroll_snapshot` 用 `scroll_pixels` 产生 pixels；snapshot 携带显式 F、history、residual、row_height 和 k_active。
4. UI 的滚动条、selection、UIA 分别用 `scroll_view_top`、`scroll_row_from_bottom` 计算自己的坐标；renderer 用 `scroll_view_top` 驱动 content window 和 overlay scrollbar。

### 3.3 外部 F、历史变化和 alternate

- screen buffer 始终是 F 的权威所有者；UI 每次操作接收当前 screen F。`window_scroll_state` 不保存第二份 F 或绝对像素位置。
- 历史裁剪、非 UI resize、完整历史修复产生的新 F，在下一次 UI 入口使用；residual 保留，row_height 变化时 clamp。
- alternate 激活时 UI 将 main 滚动状态置为 F=0、residual=0、K inactive；alternate main 显示窗口不参与 main 的 V/K 计算。
- `update_scroll_content` 等内部断言保证 UI 发布的 F 与内容同步不互相覆盖；K 只在允许的用户滚动路径激活。

### 3.4 Renderer 发布

1. provider 在 console 锁内生成 snapshot，携带物理 pixels/F/history/residual/row_height/k_active。
2. `current_renderer_window_locked`：F!=0 且 K active 时发布 `scroll_window` 结果；否则发布 `scroll_display_window` 结果。
3. renderer worker 在独立线程按 snapshot 更新 content window、滚动条、content surface 和 composition；不读取 UI 模型，不重建 F，不在 renderer 维护历史。
4. frame columns/rows 始终来自 screen buffer/view；renderer 不重新执行 client grid 计算，只使用共享 inverse 关系计算 content surface 宽度。

## 4. 模块边界

| 层 | 拥有的状态/策略 | 使用共享计算 |
| --- | --- | --- |
| screen buffer | H/M、grid extent、F、history layout；F 的裁剪和布局同步 | F 锚点、visible/display window 的消费者语义 |
| UI (`libcorewindow`) | 物理 client→DIP、grid 的 UI 入口、residual、K active、输入请求、hit-test/selection/UIA、初始窗口尺寸 | 全部 grid/client、line-height、scroll pixels/view_top/window 公式 |
| renderer (`libcoreui`) | 物理 frame/content window、content surface bucket、内容环滑动/覆盖、overlay scrollbar、行缓存 | grid inverse、K 容量/窗口、view_top/display window、line-height |
| scrollbar (`libscrollbar`) | track/thumb/hit/travel 几何 | 不复制到 UI/renderer；UI 拖拽复用 `scrollbar::compute` |

只保留模块内部的计算包括：`window_scroll_state` 的 wheel/drag 请求合并和 F/residual 行差拆分、selection 的单元格命中、window management 的 frame/最小跟踪尺寸、renderer content window 的 ring 滑动和覆盖判断、content surface bucket 选择、scrollbar 的视觉/hit 几何。另一个 UI-only 的 `cell_grid_layout` 已从 `libcoreui` 移到 `libcorewindow`；它只负责 cell 坐标和 hit-test 包装，不承载跨模块 grid 公式。

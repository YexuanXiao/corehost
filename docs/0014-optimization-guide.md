# 优化指南：判定方法、优化方式与案例

本文是一份通用代码优化指南，重点总结以下问题：

- 一个状态变量是否应该保留、删除、改成参数，或移到其他所有者？
- 一个缓存和缓存比较应该怎样设计？
- 什么时候应该复用调用方已有数据，什么时候应该保留 scratch buffer？
- COM 对象应该保存为 `com_ptr`、按引用传递，还是只能在 D3D12 API 边界临时使用裸指针？
- 如何验证优化确实修复了根因，且没有引入新问题？

示例来自本项目的 D3D12 渲染器、窗口 target、内容 surface 和 composition 相关代码，但判定方法本身不限于渲染器。

## 1. 总原则

优化首先保证正确性，其次才是减少状态、复制、分配、提交次数和 API 调用次数。

一条重要原则是：

> 优化的目标不是“成员越少越好”，而是让每个状态有明确的所有者，让每个数据结构承担明确的语义，并避免重复维护同一事实。

优化前应先区分四类数据：

| 类别 | 典型例子 | 默认处理 |
|---|---|---|
| 持久对象 | device、command queue、swapchain、pipeline、surface | 由拥有者保存 |
| 配置状态 | clear color、text correction、bar width、client extent | 在变化时设置，后续多次使用 |
| 缓存状态 | 上次提交的 composition 输入、缓存的有效性、变化检测状态 | 必须定义失效点和比较规则 |
| 临时调用数据 | 本次渲染的 extent、本次矩形的列表、初始化时使用的窗口句柄 | 优先参数传递，不长期保存 |

## 2. 判定清单

对任何成员变量、缓存或函数接口，按以下顺序判断。

### 2.1 谁是唯一事实来源

先问：这个值的权威来源在哪里？

- 如果另一个对象已经拥有它，不要复制并独立维护。
- 如果只是读取，优先从拥有者读取。
- 如果复制是为了作为一次调用的输入快照，必须说明为什么快照是必要的。

例如：

- `d3d12_window_target` 的 `pending_content_extent_` 与待提交 content surface 的 `extent()` 重复，删除后直接从 surface 读取。
- `composition_scrollbar_visible_`、`composition_thumb_y_` 与 composition tree 内部状态重复，改为读取 composition tree。
- `d3d12_content_surface::device_` 保存后没有任何使用者，删除。

**判定依据**：同一个事实由两个地方保存，就存在更新遗漏和不一致的风险。

### 2.2 是否只使用一次或只在初始化时使用

如果值只在初始化路径或单次调用中使用，而且调用方已经拥有它，优先改为参数。

例如：

- `d3d12_window_renderer::window_`、`dpi_` 只用于创建 swapchain，改为参数；
- `size_` 改为 `initialize()`、`render_content()` 的显式 extent 参数；
- `d3d12_window_target::window_` 改为传参；
- `d3d12_upload_arena::device_` 只在创建/扩容 upload resource 时使用，改为 `allocate()` / `grow()` 参数；
- `d3d12_swapchain::device_` 只用于创建 RTV，改为 `create_rtvs()` 参数。

**判定依据**：只使用一次的数据如果仍作为成员保存，会增加生命周期、初始化和清理状态的复杂度。

### 2.3 是否需要长期保存在本对象

如果数据在后续多次调用中持续使用，并且调用方不一定会继续持有它，那么保留成员是合理的。

但如果：

- 调用方已经拥有该值；
- 本对象在两次调用之间不需要该值；
- 调用时传入不会增加新的状态；

那么参数化可以消除非拥有指针或重复缓存。

例如 `d3d12_window_target` 最终不再保存 `device_`、`queue_`，而是在创建 surface 的调用点由 renderer 传入。

### 2.4 是否是重复的状态表示

同一个状态如果由多个变量共同表达，应该考虑合并：

- 一个有效性标志加一份缓存值，可以改为 `std::optional<缓存类型>`；
- 两个布尔值表示有限状态机，可以改为枚举；
- 多个并列字段永远一起变化，可以合并为一个结构体。

例如：

- `composition_initialized_` + 缓存改为 `std::optional<content_view_state>`；
- `staging_` + `adopted_` 改为 `configure_phase { active, staged, adopted }`；
- `frame_open_` 与 `d3d12_frame_context::recording_` 生命周期完全一致，删除前者。

**判定依据**：如果一个组合能表达非法状态，说明状态模型还可以收敛。

### 2.5 是否是派生值

对派生值不能只看“能否算出来”，还要看：

- 计算是否涉及精度损失；
- 是否涉及实际资源尺寸、对齐或平台限制；
- 重新计算是否会重复同一套公式；
- 派生值是否被用作权威边界。

例如 `content_view_state::surface_height` 数学上可以由 `rows` 和 `row_height` 推导，但：

- `window_rows` 使用 double 计算行高；
- 传给 composition 的 `row_height` 使用 `render`（float）；
- 使用 float 重新计算不保证与实际 texture 高度一致；
- 它同时是实际 content surface 的高度和 clip 边界。

因此保留权威快照，而不是在消费者处重新计算。

### 2.6 缓存是否有效

缓存必须回答三个问题：

1. 什么情况下有效？
2. 什么情况下必须失效？
3. 比较哪些字段才足够？

以下情况必须使缓存失效：

- 对象被 reset；
- 创建 reinitialize；
- swapchain 或 surface 被替换；
- pending configure 被 adopt；
- 资源所属的 generation 发生变化。

例如 composition 缓存需要在以下路径清空：

- `renderer.reset()`；
- `configure_content()`；
- `adopt_pending_composition()`。

### 2.7 缓存比较粒度是否合适

缓存键应包含所有真正影响输出的状态，同时避免包含当前状态下不会影响输出的字段。

本项目中：

- `client_extent` 必须始终比较，因为 root clip 可能因窗口高度变化而移动；
- 内容不可见时，内容行数、行高、slot 等变化不一定需要提交；
- scrollbar 不可见时，thumb 位置变化不需要提交；
- scrollbar 状态从 composition tree 读取，避免再存一份；
- 内容显示时才比较完整 `content_view_state`。

**判定依据**：过度严格的比较会制造无意义提交；遗漏关键字段会造成状态不生效。

### 2.8 数据是否已经在调用方手中

如果调用方已经拥有最终类型的数据，renderer 不应再复制一份。

例如：

- `renderer_content_damage::build_row_bands()` 直接生成 `D3D12_RECT`；
- renderer 使用 `std::span<const D3D12_RECT>`；
- 删除 `d3d12_window_renderer::draw_rects_` 及其每帧复制。

但如果数据需要跨多次 API 调用复用、避免重复分配，且调用方无法提供，则 scratch buffer 可以保留在消费者或生产者内部。

### 2.9 是否允许无所有者代码存在

删除前先全仓库检索调用者，再判断：

- 类型或文件完全无调用者：删除；
- 公开方法无调用者：删除；
- 重复的两个实现：保留权威实现，删除另一个；
- 无状态包装类：考虑改为自由函数。

本项目删除或合并过：

- `d3d12_composition_target.hpp`（无调用者）；
- `d3d12_frame_recorder`（合并 command list 访问和局部 barrier/copy 操作）；
- `d3d12_texture_uploader`（改为自由函数 `upload_texture`）；
- 无参数的 `d3d12_window_renderer::render()`；
- `renderer_presenter::present_base()`；
- 无调用者的 `client_extent()`、`bar_width()`、`texture()`、`swapchain()` 等。

### 2.10 是否可以使用已有类型别名

优先使用项目领域别名和标准容器，而不是重复写底层类型：

- `interop::row_count`
- `interop::render`
- `interop::window_coordinate`
- `interop::window_extent`
- `std::array<interop::render, 4>` 代替裸 `float[4]`

### 2.11 COM 对象的所有权与传递规则

这是项目中的重要约定：

1. **需要保存为成员**：使用 `winrt::com_ptr<T>`。
2. **需要传给下游保存**：使用 `const winrt::com_ptr<T> &`，下游复制保存。
3. **只在调用期间使用、不保存**：使用 `T &`，不要使用裸指针。
4. **只有在 D3D12 API 边界**（例如 `ID3D12CommandList *lists[]`、`ID3D12DescriptorHeap *heaps[]`、D3D12 结构体的 `pResource` 字段）才使用临时裸指针。
5. 如果 COM 对象既不需要保存、也不需要传递，直接删除成员。

典型例子：

- `d3d12_composition_tree` 保存的 content/track/thumb swapchain 改为 `com_ptr`；
- `initialize()` / `adopt_swapchains()` 接收 `const winrt::com_ptr<IDXGISwapChain3> &`；
- `d3d12_frame_context::command_list()` 返回 `ID3D12GraphicsCommandList &`；
- `d3d12_device::device()`、`d3d12_command_queue::queue()` 返回 COM 接口引用；
- `d3d12_swapchain`、`d3d12_content_surface` 不再保存不需要的 device；
- `d3d12_upload_arena::allocation::resource` 保存为 `com_ptr`，因为它需要作为返回的分配结果保留；
- `d3d12_swapchain::back_buffer()` 返回 `ID3D12Resource &`，避免通过裸指针出参传递 backbuffer。

### 2.12 是否可以改用断言

内部不变量使用 `assert`，而不是用运行期 `if` 掩盖：

- 确认坐标、尺寸、slot 和 band 的边界；
- 确认状态转换合法；
- 确认 required COM 对象/资源不为空；
- 确认录制状态、pending 状态等前提。

断言用于调试，不能把内部错误的诊断逻辑长期留在 Release 路径。

## 3. 常见优化方式

### 3.1 删除重复缓存

- 改为读取唯一拥有者；
- 用 `optional` 表示缓存有效；
- 用枚举表示有限状态；
- 删除只作为其他字段副本的成员。

### 3.2 参数化

- 初始化专用参数；
- 单次调用专用参数；
- 调用链已经拥有的依赖；
- 不再需要长期保存的非拥有指针。

### 3.3 精确化缓存比较

- 包含所有影响实际输出的字段；
- 排除当前状态下不影响输出的字段；
- 把独立视觉副作用纳入比较，例如 root clip；
- 在对象替换时显式失效。

### 3.4 复用生产者数据

- 生产者直接生成消费者需要的类型；
- 使用 `std::span` 提供只读视图；
- 删除重复 vector；
- 保留 scratch buffer 时说明其跨调用复用目的。

### 3.5 复用局部计算

- 同一个判定条件抽成共享函数，例如 `content_view_state::shows_content()`；
- 避免调用方和被调用方分别判断同一语义；
- 避免相同的 COM 指针或状态在两个对象中重复保存。

### 3.6 接口简化

- 无状态类是自由函数；
- 非拥有 COM 对象用引用；
- 有所有权的 COM 对象用 `com_ptr`；
- 没有调用者的代码和接口删除；
- 类型别名统一。

## 4. 项目案例

### 4.1 子行高度增加导致底部透明

**问题现象**：窗口高度增加小于一行时，新增底部区域显示透明内容；改变宽度后恢复。

**根因**：

- 内容行数没有变化，`content_view_state` 原本不包含 client extent；
- `update_client_extent()` 更新了 composition clip，但没有提交；
- `update_composition()` 因缓存比较未包含 client extent 而提前返回；
- 新 clip 没有 commit，底部区域落在旧 clip 之外。

**处理**：

- 将精确 `client_extent` 放入 `content_view_state`；
- composition 缓存比较始终包含 client extent；
- 使用 `std::optional<content_view_state>` 作为缓存有效状态。

**验证**：

- 窗口高度从 597 增加到 620，逐像素比较客户端底部 30 行；
- 修复前透明度像素随高度增加增长；
- 修复后各高度保持恒定背景像素；
- 真实交互确认底部不再透出后方窗口。

### 4.2 scrollbar 不可见时 thumb 变化导致无效提交

**问题**：`composition_thumb_y_` 在 scrollbar 不可见时仍参与比较，thumb 位置变化会引发无意义的 composition commit。

**处理**：

- scrollbar 可见性从 composition tree 读取；
- thumb 仅在 scrollbar 可见时比较；
- renderer 不再保存 `composition_scrollbar_visible_` 和 `composition_thumb_y_`。

**判定**：仅在实际输出受该字段影响时才把它作为提交条件。

### 4.3 内容不可见时完整状态比较过粗

**问题**：内容隐藏时，行数、行高、slot、offset、surface height 变化不会影响实际 composition，但完整结构体比较仍会触发提交。

**处理**：

- 始终比较 `client_extent`；
- 使用 `shows_content()` 判断有效可见性；
- 只在内容显示时比较完整 `content_view_state`。

### 4.4 `frame_open_` 与 `recording_` 重复

**问题**：`d3d12_window_renderer` 自己维护 `frame_open_`，但 `d3d12_frame_context` 已经有相同生命周期的 `recording_`。

**处理**：

- 删除 `frame_open_`；
- `d3d12_frame_context::recording()` 作为唯一状态查询；
- `begin_frame()`、`configure_content()`、`wait_for_gpu_idle()` 统一使用该查询。

### 4.5 target 的三个配置状态

**问题**：`staging_` / `adopted_` 两个布尔值只能表示 active、staged、adopted 三种状态，第四个组合非法。

**处理**：

- 改为 `configure_phase` 枚举；
- 删除 `pending_slot_`，由 active slot 计算 inactive slot；
- 删除 `pending_content_extent_`，由待提交 surface 的 `extent()` 获取；
- `window_`、`device_`、`queue_` 改为调用参数。

### 4.6 重复的矩形列表

**问题**：renderer 每帧从 `renderer_content_damage` 复制一份 `D3D12_RECT`。

**处理**：

- damage 直接输出最终 `D3D12_RECT`；
- renderer 接收 `std::span<const D3D12_RECT>`；
- 删除 `draw_rects_` 成员和逐帧转换。

### 4.7 无状态包装类

- `d3d12_texture_uploader` 没有成员状态，改为 `upload_texture()` 自由函数；
- `d3d12_frame_recorder` 只是 command list 的临时视图，删除后：
  - command list 访问合并到 `d3d12_frame_context::command_list()`；
  - 纹理 barrier/copy 操作合并到 upload 函数内部；
  - 其他接口直接接收 command list 引用。

### 4.8 COM 对象传递

**原问题**：

- 部分函数使用 `ID3D12Device *` / `ID3D12GraphicsCommandList *` 参数；
- composition tree 用裸指针保存 swapchain；
- swapchain 暴露裸 `get()`；
- content surface 用裸指针出参返回 backbuffer。

**处理**：

- 需要保存的 COM 对象全部使用 `com_ptr`；
- 传递给下游保存时使用 `const com_ptr &`；
- 调用期间使用的 COM 对象使用接口引用；
- D3D12 API 边界使用临时 `&reference`；
- 删除无调用者的 `IDXGISwapChain3 *get()`、`ID3D12Resource *&` 出参等接口。

## 5. 验证方法

优化不能只依赖“看起来更简单”。建议至少执行以下检查：

1. 全项目 Release 构建；
2. 全量自动测试；
3. 真实交互验证；
4. 对关键渲染路径做像素或状态检查；
5. 对新增/修改的缓存比较做失效路径检查；
6. 对 COM 生命周期变化检查引用计数和释放路径；
7. 对性能相关改动检查是否减少了实际提交、复制或分配，而不是只减少成员数量。

本项目的具体验证包括：

- 子行高度增加时客户端底部像素检查；
- 多次完整窗口尺寸切换；
- 大量输出后的滚动条显示；
- 滚轮滚动时 thumb 更新；
- 输入触发 partial content 更新。

## 6. 提交前检查表

- [ ] 是否确认了唯一事实来源？
- [ ] 是否删除了重复状态或重复数据？
- [ ] 初始化专用数据是否改为参数？
- [ ] 缓存是否有明确的有效性和失效点？
- [ ] 缓存键是否既完整又不过度？
- [ ] 是否避免了重复复制和临时分配？
- [ ] COM 对象是否按所有权规则使用 `com_ptr` / 引用？
- [ ] 是否避免将裸指针传入业务接口？
- [ ] 内部不变量是否有断言或测试？
- [ ] 是否删除了无调用者代码？
- [ ] 类型别名和 `std::array` 是否统一？
- [ ] Release 构建和全量测试是否通过？
- [ ] 是否完成真实交互验证？
- [ ] 是否在提交后重新审查根因和性能影响？

## 7. 结论

优化的核心不是刻意减少成员数量，而是：

1. 每个状态有唯一所有者；
2. 只使用一次的数据通过参数传递；
3. 重复的派生状态优先删除，除非存在精度、资源或平台语义；
4. 缓存要有明确的有效性、失效点和精确比较范围；
5. 调用方已经拥有的数据不要在消费者中复制；
6. 需要保存的 COM 对象使用 `com_ptr`，临时使用的 COM 对象使用引用，裸指针只出现在底层 API 边界；
7. 无调用者代码直接删除，无状态包装优先改为自由函数；
8. 内部不变量使用断言，外部行为用测试和真实交互验证。

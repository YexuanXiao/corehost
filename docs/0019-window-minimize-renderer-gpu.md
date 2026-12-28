# 窗口最小化时的渲染器 GPU 资源挂起与恢复

## 1. 目的

- 窗口最小化时释放 renderer 的 GPU 资源，停止向 GPU 提交工作。
- 窗口恢复时按当前窗口尺寸、DPI 和 console 状态重建 GPU 资源，并完整重画。
- 保留 renderer 线程、DWrite 和 CPU 缓存，避免最小化影响 console、滚动、selection、UIA 和输入语义。

## 2. 决策

1. **只释放 GPU 资源**。不停止 renderer 线程，不销毁 `renderer_view_worker`、DWrite `text_engine`、CPU glyph/color atlas、history mirror、row/quad cache 和 console/UI 状态。
2. **仅由实际最小化触发**。只处理 `WM_SIZE(SIZE_MINIMIZED)`；不处理遮挡、DWM cloaked 或虚拟桌面切换。
3. **立即请求释放**。收到最小化事件后立即请求释放，不增加延迟或 grace period；当前帧在安全边界完成后释放。
4. **最小化不是布局 resize**。不写入零尺寸 `client_size_`，不修改布局、滚动、selection、K_active 或 console 屏幕尺寸。
5. **恢复时尺寸和 DPI 未变化则跳过布局**。只恢复 GPU；只有尺寸或 DPI 真正变化时才走现有 `handle_resize`。
6. **GPU 生命周期由 renderer worker 管理**。UI 只维护一个“期望最小化”的原子状态；renderer 线程负责实际释放、重建和就绪状态。
7. **恢复初始化失败沿用现有 renderer failure 路径**。无法重新初始化时报告失败，不无限重试。
8. **设备丢失恢复可以被最小化中止**。恢复重试期间收到最小化请求时，终止重试并转入 GPU 挂起。
9. **由配置控制 GPU 挂起，默认关闭**。`render.suspend_gpu_on_minimize` 只决定最小化时是否释放 GPU；事件语义始终是独立的 `minimize` 事件，不再产生零尺寸 resize。关闭时 GPU 保持就绪。

## 3. 实现方式

### 3.1 事件与状态

- `renderer_view_worker` 通过已有的 `const config::corehost_config &` 直接读取 `config.render.suspend_gpu_on_minimize`，不在调用链中拆成独立的 bool 配置参数。
- `real_window_source` 始终将 `WM_SIZE(SIZE_MINIMIZED)` 翻译为独立的 `window_input_event::kind::minimize`；不更新 `client_size_`，不产生零尺寸 `resize`。
- `real_window_app` 在进入 console lock 之前写入期望最小化状态；最小化事件继续走正常 console 收尾路径，使 pending console/control 更新仍能 flush。`handle_input` 没有 minimize 分支，不修改布局。
- 所有 resize 事件在 console lock 外调用 `renderer.set_window_minimized(false)`；普通 resize 时该状态本来就是 false。
- `set_window_minimized()` 只写原子期望状态并唤醒 renderer，不等待、不 join、不调用 present；开关关闭时直接忽略。
- renderer 的实际 GPU 状态直接使用 `renderer_presenter::initialized()`，不增加单独的 GPU 就绪布尔值。
- GPU 已释放时，renderer 只等待 stop/wake，不等待 damage 或 compositor clock；唤醒后重新检查期望状态和实际状态。

### 3.2 最小化时的释放

- `renderer_view_worker` 在安全边界看到期望最小化且 `presenter_.initialized()` 为 true 时，调用 `renderer_presenter::shutdown()`：等待最后一个已提交帧完成，再 reset D3D12 renderer。
- 释放范围包括 D3D12 device、command queue、frame context、pipelines、descriptor heaps、SRV allocator、content/composition swapchain、window target、DirectComposition GPU 对象、GPU text/color atlas、image textures、upload arena、quad buffers 和 GPU content surface。
- 不释放 renderer 线程、`renderer_thread_host`、`renderer_view_worker`、`text_engine`、CPU glyph/color atlas、CPU image 源数据、history mirror、row cache、quad cache、scrollbar/selection/composition 的 CPU 状态以及 console/session/UIA/TSF 状态。
- GPU 已释放时，renderer 不调用任何依赖 D3D 资源的 API。

### 3.3 恢复时的重建

- 期望恢复且 `presenter_.initialized()` 为 false 时，先执行一次 provider sync，取得当前 `view_.client_size()` 和 `view_.dpi()`，让 history mirror 追上最小化期间的输出变化。
- client extent 为零时保持 GPU 释放并继续等待；不得用零尺寸初始化 D3D。
- 使用当前窗口句柄、client extent、DPI、同一个 `text_engine` 和配置调用 `renderer_presenter::initialize()`。
- 恢复需要失效的 GPU 侧索引：
  - glyph/color atlas 标记需要重新上传；
  - 清除 image texture 的 GPU 存在/代数索引；
  - content surface 的 GPU 有效性失效，但保留 `configured_` 和 CPU 几何、quad 数据；
  - overlay painter 的 GPU surface 失效：清除 overlay quads，并强制下一帧重建和 present track/thumb，即使 scrollbar 视觉状态与 content geometry 都未变化；
  - 清空 blink timer 相位，设置 `force_pull`、`first_frame`、`cursor_dirty`，并将 content damage 设为 full。
- 恢复不设置 presenter 的 full-redraw 标志，避免尺寸未变时误触发布局 resize 和 CPU row/quad cache 重置。
- 恢复后的第一帧完整拉取 provider、重建 surface/quads、重传 atlas/image、重建 composition，然后 present；后续帧回到增量渲染。

### 3.4 设备丢失恢复

- device-lost retry 使用现有 `0/500/2000/8000` 毫秒退避，但等待期间观察 stop/wake 和最小化期望状态。
- 最小化使恢复中止时，reset GPU 并返回 `suspended`；worker 回到挂起等待，不再继续重试。
- 其他恢复失败沿用现有 renderer failure 路径。
- 恢复初始化或释放时，真实 GPU 初始化/释放统一复用 `renderer_presenter::initialize()`、`shutdown()` 和 `reset()`。

## 4. 流程

### 4.1 最小化

1. 窗口线程收到 `WM_SIZE(SIZE_MINIMIZED)`。
2. `real_window_source` 生成最小化事件，不修改 `client_size_`。
3. `real_window_app` 写入期望最小化状态并唤醒 renderer；事件继续走正常 console 收尾路径，提交 pending console/control 更新。
4. renderer 在安全边界释放 GPU 资源。
5. renderer 进入只等待 stop/wake 的挂起状态；最小化期间 console 输出和 UI 状态继续更新，但 renderer 不提交 GPU 帧。

### 4.2 恢复

1. Windows 产生普通尺寸的 `WM_SIZE(SIZE_RESTORED/SIZE_MAXIMIZED)`。
2. UI 通过现有 resize 路径处理；GPU 已挂起且 client size、DPI 都未变化时，`handle_resize` 直接返回，不改变 selection、K_active 或滚动状态；否则按现有规则更新布局。
3. console lock 释放后，UI 写入期望恢复状态并唤醒 renderer。
4. renderer 先同步 provider，再使用当前尺寸和 DPI 重建 GPU，使 GPU 侧索引失效并设置首帧重画状态。
5. 首帧完整重建并 present，之后恢复增量渲染。

### 4.3 快速切换与关闭

- 最小化/恢复事件只写期望状态并唤醒 renderer，不排队命令；重复或快速切换由最新期望状态自然合并。
- 快速最小化后立即恢复时，renderer 可能尚未释放 GPU；此时不进行无意义的释放和重建。
- 应用关闭或停止事件到达挂起等待时，renderer 退出；GPU 已初始化时先执行正常 shutdown，否则 reset 清理。

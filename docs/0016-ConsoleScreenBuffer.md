# CreateConsoleScreenBuffer：OpenConsole 实现与 CoreHost 差距

## 1. OpenConsole 的实现

`CreateConsoleScreenBuffer` 在 OpenConsole 中不是简单地再打开一次 `\Output`，而是创建一个独立的 `SCREEN_INFORMATION`。

### 1.1 协议入口

```text
CreateConsoleScreenBuffer
  → CONSOLE_IO_CREATE_OBJECT
  → CD_IO_OBJECT_TYPE_NEW_OUTPUT
  → IoDispatchers::ConsoleCreateObject
  → ConsoleCreateScreenBuffer
```

`terminal/src/server/IoDispatchers.cpp` 的 `ConsoleCreateObject`：

- 根据 `ObjectType` 分派；
- `CD_IO_OBJECT_TYPE_NEW_OUTPUT` 调用 `ConsoleCreateScreenBuffer`；
- 成功后用 `deviceComm->PutHandle(handle.get())` 把新对象 handle 返回客户端；
- `CompleteIo` 成功后 `handle.release()`，句柄所有权转移给驱动。

### 1.2 新 screen buffer 的创建

`terminal/src/host/directio.cpp` 的 `ConsoleCreateScreenBuffer`：

1. 只接受 `CONSOLE_TEXTMODE_BUFFER`，其他 flags 返回 `STATUS_INVALID_PARAMETER`；
2. 用当前活动 buffer 的 viewport/font/attributes 创建新的 `SCREEN_INFORMATION`；
3. 通过 `AllocateIoHandle(Output, DesiredAccess, ShareMode, handle)` 创建输出句柄；
4. `SCREEN_INFORMATION::s_InsertScreenBuffer(ScreenInfo)` 加入全局 screen buffer 列表；
5. 返回独立的 screen buffer handle。

### 1.3 handle 与 screen buffer 的绑定

`ConsoleHandleData` 保存：

```cpp
PVOID _pvClientPointer; // SCREEN_INFORMATION* 或 InputBuffer*
```

API 分发时通过消息里的 `Object` 找到 `ConsoleHandleData`，再取得对应的 `SCREEN_INFORMATION`。因此：

- 每个 output handle 指向自己的 screen buffer；
- 对某个 handle 的 `WriteConsole`、`GetConsoleScreenBufferInfo`、`SetConsoleScreenBufferSize` 等只作用于该 buffer；
- 多个 handle 可以共享同一个 buffer。

### 1.4 SetConsoleActiveScreenBuffer

`terminal/src/host/getset.cpp` 的 `SetConsoleActiveScreenBufferImpl`：

- 如果目标 buffer 已经是活动 buffer，直接返回；
- 否则通过 `VtWriter.WriteScreenInfo(newContext, oldSize)` 把新 buffer 全量写给终端；
- 调用 `SetActiveScreenBuffer(newContext.GetActiveBuffer())`；
- `SetActiveScreenBuffer` 更新 `gci` 的活动 output buffer，刷新字体、清输入缓冲、更新窗口尺寸并重绘。

### 1.5 关闭与引用计数

`terminal/src/server/ObjectHandle.cpp` 的 `_CloseOutputHandle`：

- 对 screen buffer 做引用计数；
- 最后一个 handle 关闭时 `s_RemoveScreenBuffer`；
- 如果关闭的是活动 buffer，则切回剩余 buffer 并重新写屏。

## 2. CoreHost 当前行为

CoreHost 目前**没有 Win32 多 screen buffer 模型**。

### 2.1 创建对象

`libcoreio/io_state.hpp` 的 `handle_create_object`：

```cpp
case CD_IO_OBJECT_TYPE_NEW_OUTPUT:
    created = win32::duplicate_handle(connection_.output_handle());
    alternate_output_id_ = reinterpret_cast<std::uintptr_t>(created.get());
    break;
```

它复制的是**同一个 console output 对象的第二个 handle**，没有创建新的 `screen_buffer`，也没有独立的 cursor/attributes/viewport。

### 2.2 SetConsoleActiveScreenBuffer

`libconsole/console_api.hpp`：

```cpp
void set_active_screen_buffer(coreio::io_msg &message) noexcept
{
    const bool alternate = objects_.alternate_object != 0 && message.descriptor.Object == objects_.alternate_object;
    buffer_.set_alternate(alternate);
    ...
}
```

这不是 Win32 的 screen buffer 切换，而是 VT 的 alternate screen 切换：

```cpp
// screen_buffer.hpp:
// Win32 multiple screen buffers are not modeled.
// This is the VT alternate screen.
```

### 2.3 共享状态

`console_api` 只有一个：

```cpp
screen::screen_buffer &buffer_;
```

以及一个全局 `console_state &state_`。

所以：

- `CreateConsoleScreenBuffer` 返回的 handle 实际指向当前主 buffer；
- 写这个 handle 会改当前屏幕；
- `SetConsoleActiveScreenBuffer` 传入新 handle 不会切换到另一个 buffer；
- `GetConsoleScreenBufferInfo` / `SetConsoleScreenBufferSize` 无法按 handle 区分；
- output mode、cursor、default attributes 仍由全局 `console_state` 共享。

## 3. CoreHost 需要如何支持

### 3.1 Screen buffer registry

在 `console_context` 中增加：

```cpp
struct console_screen
{
    screen::screen_buffer buffer;
    screen_buffer_state state;
    std::uint32_t handle_refs{};
};

std::vector<std::unique_ptr<console_screen>> screens_;
console_screen *active_;
std::unordered_map<std::uintptr_t, console_screen *> object_map_;
```

- `screens_[0]` 是初始主 buffer；
- `CreateConsoleScreenBuffer` 新建 `console_screen`；
- `object_map_` 把客户端 handle/Object 值映射到 buffer；
- `SetConsoleActiveScreenBuffer` 只切换 `active_`；
- 关闭对象时递减 `handle_refs`，最后一个引用释放 buffer。

### 3.2 拆分 per-buffer 状态

OpenConsole 的 `SCREEN_INFORMATION` 自己持有：

- output mode；
- default attributes/style；
- cursor；
- viewport/scroll region；
- tab stops；
- alternate screen。

CoreHost 当前这些都在全局 `console_state`。需要拆分：

```text
console_state（全局）
  input mode / code page / title / input history / measurement

screen_buffer_state（每个 buffer）
  output_mode
  default_style / default_attributes
  cursor_state
  viewport / scroll_top / scroll_bottom
  saved cursor
  output damage flags
```

### 3.3 输出 API 按 Object 解析 buffer

`console_api` 的每个输出 API 需要从：

```cpp
buffer_.write(...)
state_.output_mode
```

改为：

```cpp
auto &target = screen_for(message.descriptor.Object);
target.buffer.write(...);
target.state.output_mode
```

涉及：

- `WriteConsole`
- `WriteConsoleOutput`
- `FillConsoleOutput*`
- `ScrollConsoleScreenBuffer`
- `SetConsoleCursorPosition`
- `Get/SetConsoleScreenBufferInfo`
- `SetConsoleScreenBufferSize`
- `SetConsoleTextAttribute`
- `SetConsoleMode`（output 部分）
- `SetConsoleActiveScreenBuffer`

### 3.4 创建/关闭/切换语义

`CreateConsoleScreenBuffer`：

1. 新建 `console_screen`，尺寸取当前活动 buffer；
2. 创建新的 ConDrv output handle；
3. 登记 `object_map_`；
4. `handle_refs = 1`。

`CloseObject`：

1. 从 `object_map_` 移除；
2. 递减引用；
3. 最后一个引用销毁 buffer；
4. 如果关闭的是活动 buffer，切回主 buffer 并全量重绘。

`SetConsoleActiveScreenBuffer`：

1. 通过 Object 找到 `console_screen`；
2. 设置 `active_`；
3. 触发一次全量重绘（等价于 OpenConsole 的 `WriteScreenInfo`）；
4. 清空输入缓冲（OpenConsole 也这样做）。

### 3.5 终端输出

`console_context::take_output` 当前总是使用 `screen_`。

需要：

- `console_output.screen` 指向 `active_->buffer`；
- `console_output.state` 指向 `active_->state`；
- 切换时设置“全量重绘”标志；
- `render_state` 在切换时输出完整屏幕，而不是增量。

## 4. 能否让所有 screen buffer 共用一个 handle

如果“共用一个 handle”指所有 `CreateConsoleScreenBuffer` 返回**同一个 HANDLE 值**，不可行：

1. `CloseHandle` 会关闭这个共享 handle，之后标准输出和其它逻辑 buffer 的写入都会失效；
2. `SetConsoleActiveScreenBuffer(handle)` 需要靠 handle 值区分目标 buffer，同一个值无法表达切换；
3. 多个调用返回相同值，客户端无法安全地分别关闭；
4. 重复 `CloseHandle` 会对同一个 handle 二次关闭。

Windows 的 HANDLE 是进程内的句柄值，不是“对象引用”；共享对象必须通过 `DuplicateHandle` 得到**不同的 handle 值**。

当前实现使用的是：

```cpp
win32::duplicate_handle(connection_.output_handle());
```

每次返回**不同的 handle，但指向同一个 output object**。因此：

- 可以独立关闭每个 handle；
- 但内容仍然是同一个 screen buffer；
- `SetConsoleActiveScreenBuffer` 不能真正切换。

### 4.1 句柄释放保证

`CREATE_OBJECT` 的 completion 现在**立即提交**，不再等下一次 `READ_IO` piggyback：

- `handle_create_object` 在准备 completion 后直接调用 `complete_io`；
- `complete_io` 成功后才 `created.release()`，把 handle 交给客户端；
- 如果 `complete_io` 失败/抛异常，`created` 仍是本地 `win32::handle`，析构时关闭；
- `condrv_server_source` 看到 `CONSOLE_IO_CREATE_OBJECT` 时，下一次 READ_IO 不再携带上一条 completion。

因此不存在“completion 未提交但句柄已 release”的泄漏窗口。

如果目标只是“不管理额外的 screen buffer 句柄”，有两种安全选择：

- **拒绝** `CD_IO_OBJECT_TYPE_NEW_OUTPUT`，返回 `STATUS_NOT_SUPPORTED`；
- 保持当前的“独立 handle、共享 output object”别名行为，并明确文档：
  - 不提供独立内容；
  - `SetConsoleActiveScreenBuffer` 不能真正切换；
  - 只适合不依赖多 buffer 内容的兼容性场景。

不能改成所有调用返回同一个 HANDLE 值。

## 5. 实施阶段建议

### 阶段 1：独立内容 + 活动切换

- 增加 `console_screen` registry；
- `CreateConsoleScreenBuffer` 创建独立 `screen_buffer`；
- 输出 API 按 Object 解析 buffer；
- `SetConsoleActiveScreenBuffer` 切换活动 buffer；
- 暂共享 output mode/cursor/attributes。

阶段 1 能支持大多数程序的基本多 buffer 行为，但严格模式仍与 OpenConsole 不一致。

### 阶段 2：完全状态隔离

- 拆分 per-buffer `output_mode`、cursor、attributes、viewport；
- 引用计数关闭；
- 活动 buffer 全量重绘；
- 移植 OpenConsole `API_BufferTests` 的行为测试。

## 6. 结论

CoreHost 当前 `CreateConsoleScreenBuffer` 只是返回一个指向同一 output 的 handle，不是真正的独立 screen buffer。

要正确支持，需要：

1. 独立 screen buffer registry；
2. handle/Object → buffer 映射；
3. per-buffer output state；
4. 活动 buffer 切换与全量重绘；
5. 引用计数与关闭语义。

这是 `console_context` / `console_api` 的数据模型扩展，不是局部修补。
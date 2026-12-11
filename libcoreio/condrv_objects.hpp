#pragma once

#include <cstdint>

namespace corehost::coreio
{

// ConDrv 对 console_api 可见的对象标识。这里保存的是**非拥有**的值：
//
// - input_handle / output_handle 是 server_connection 所持 ConDrv 句柄的值，
//   句柄本身由 io_state 拥有，生命周期覆盖整个会话；
// - input_object / output_object / alternate_object 是返回给客户端的对象 id
//   （其数值等于客户端持有的句柄），客户端负责关闭；收到 CLOSE_OBJECT 时
//   io_state 会把这些 id 清 0；
// - console_api 只用它们做 Object 字段匹配，从不 CloseHandle，也不解引用。
//
// 因此它们的生命周期由“会话 + 客户端”保证，不能脱离 io_state 独立使用。
struct condrv_objects
{
    // 当前只建模一个 output；CreateConsoleScreenBuffer 的独立
    // screen buffer 尚未实现，详见 CreateConsoleScreenBuffer.md。
    std::uintptr_t input_object{};
    std::uintptr_t input_handle{};
    std::uintptr_t output_object{};
    std::uintptr_t output_handle{};
    std::uintptr_t alternate_object{};
};

// 窗口通路的端点（IO 状态）。由入口/app 拥有，窗口创建后写入；
// console_api 只读引用。
struct window_endpoint
{
    std::uintptr_t hwnd{};
};

} // namespace corehost::coreio

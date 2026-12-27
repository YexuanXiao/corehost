#pragma once

#include <cstdint>
#include <span>

namespace corehost::coreio
{

// ConDrv 对 console_api 可见的对象标识。这里保存的是**非拥有**的值：
//
// - input_object 是默认 input handle id（客户端没有提供 Object 时的兼容值）；
//   input_objects / output_objects / alternate_objects 是 io_state 所拥有的当前
//   打开对象 id 列表的只读视图；客户端可以通过 CREATE_OBJECT 建立多个
//   input/output handle，所有 handle 共享同一个 console 后端对象；
// - console_api 只用它们做 Object 字段匹配，从不 CloseHandle，也不解引用。
//
// 因此它们的生命周期由“会话 + 客户端”保证，不能脱离 io_state 独立使用。
struct condrv_objects
{
    // 当前只建模一个 output 后端对象；CreateConsoleScreenBuffer 的独立
    // screen buffer 尚未实现，但多个 handle 可以指向当前对象。
    std::uintptr_t input_object{};
    std::span<const std::uintptr_t> input_objects;
    std::span<const std::uintptr_t> output_objects;
    std::span<const std::uintptr_t> alternate_objects;
};

// 窗口通路的端点（IO 状态）。由入口/app 拥有，窗口创建后写入；
// console_api 只读引用。
struct window_endpoint
{
    std::uintptr_t hwnd{};
};

} // namespace corehost::coreio

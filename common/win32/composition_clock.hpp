#pragma once

// 这里只需要 STATUS_WAIT_0 / STATUS_ABANDONED_WAIT_0 / STATUS_TIMEOUT 三个常量，
// 而 winnt.h（随 windows.h 一起进来）已经定义了它们，值与 ntstatus.h 相同。
// 不包含 ntstatus.h：它和 winnt.h 重复定义同名宏，只有当 windows.h 尚未被任何
// 头引入时才不冲突——而本头会经由 win32/error.hpp 等被引入，顺序无法保证。
#include "win32/error.hpp"
#include "win32/wait.hpp"

#include <Windows.h>
#include <dcomp.h>

#include <array>
#include <concepts>
#include <cstddef>
#include <tuple>
#include <type_traits>
#include <utility>

namespace win32
{
namespace details
{

// 与 wait_any_impl 同形：handles 只取 index_sequence 覆盖的部分，
// timeout 是 tuple 的最后一个元素。
template <typename Tuple, std::size_t... Indices>
[[nodiscard]] wait_result wait_for_compositor_clock_impl(const Tuple &args, std::index_sequence<Indices...>)
{
    constexpr auto count = sizeof...(Indices);
    auto handles = std::array<HANDLE, count>{std::get<Indices>(args).get()...};
    const auto timeout_ms = static_cast<DWORD>(std::get<count>(args));

    const auto raw = ::DCompositionWaitForCompositorClock(static_cast<UINT>(count), handles.data(), timeout_ms);

    // DCompositionWaitForCompositorClock 返回 NTSTATUS，语义与 WaitForMultipleObjects 相同
    // 但用 NTSTATUS 编码：成功(0)无意义，节拍是 STATUS_WAIT_0 + count，
    // [STATUS_WAIT_0, + count) 是 handles[i]，失败为负值且不设置 GetLastError。
    const auto status = static_cast<NTSTATUS>(raw);
    if (status < 0)
    {
        // NTSTATUS 与 Win32 错误码是两套编码，不能直接 cast：
        // STATUS_INVALID_HANDLE 是 0xC0000008，其 Win32 码是 6。必须经
        // RtlNtStatusToDosError 翻译，否则 error 里存的是无意义的 NTSTATUS 位型。
        throw static_cast<error>(static_cast<DWORD>(::RtlNtStatusToDosError(status)));
    }

    constexpr auto wait_base = static_cast<NTSTATUS>(STATUS_WAIT_0);
    constexpr auto tick = static_cast<NTSTATUS>(STATUS_WAIT_0 + count);
    if (status == tick)
    {
        return {wait_status::signaled, count}; // 合成器时钟节拍
    }
    if (status >= wait_base && status < tick)
    {
        return {wait_status::signaled, static_cast<std::size_t>(status - wait_base)};
    }
    if (status == static_cast<NTSTATUS>(STATUS_TIMEOUT))
    {
        return {wait_status::timeout, 0};
    }
    constexpr auto abandoned_base = static_cast<NTSTATUS>(STATUS_ABANDONED_WAIT_0);
    if (status >= abandoned_base && status < static_cast<NTSTATUS>(STATUS_ABANDONED_WAIT_0 + count))
    {
        return {wait_status::abandoned, static_cast<std::size_t>(status - abandoned_base)};
    }

    // STATUS_GRAPHICS_PRESENT_OCCLUDED 等：非负但不在上述区间内。
    // 同样走 RtlNtStatusToDosError；若它映射为 success(0)，说明这个状态在 Win32
    // 侧没有对应错误码，但仍然落在"无法解释的返回值"上，因此照旧抛出。
    throw static_cast<error>(static_cast<DWORD>(::RtlNtStatusToDosError(status)));
}

} // namespace details

// 与 wait_any 同形：句柄在前，timeout 是最后一个参数。
// 唯一区别是"合成器时钟节拍"也返回 signaled，其 index == 句柄数。
template <typename... Args>
    requires(sizeof...(Args) >= 2)
[[nodiscard]] wait_result wait_for_compositor_clock(const Args &...args)
{
    auto tuple = std::tuple<const Args &...>{args...};
    using object_indices = std::make_index_sequence<sizeof...(Args) - 1>;
    using last_arg = std::remove_cvref_t<std::tuple_element_t<sizeof...(Args) - 1, decltype(tuple)>>;
    static_assert(sizeof...(Args) - 1 <= MAXIMUM_WAIT_OBJECTS,
                  "wait_for_compositor_clock exceeds MAXIMUM_WAIT_OBJECTS");
    static_assert(std::convertible_to<last_arg, DWORD>, "wait_for_compositor_clock timeout must be the last argument");
    static_assert(details::wait_objects<decltype(tuple), object_indices>::all_waitable,
                  "wait_for_compositor_clock objects must provide get() returning HANDLE");
    return details::wait_for_compositor_clock_impl(tuple, object_indices{});
}

// 节拍到达？index == count 表示时钟节拍，与真实句柄索引不冲突。
[[nodiscard]] inline bool compositor_tick(const wait_result &result, std::size_t count) noexcept
{
    return result.signaled() && result.index == count;
}

} // namespace win32

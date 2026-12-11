#pragma once

#include "win32/error.hpp"

#include <Windows.h>

#include <array>
#include <cassert>
#include <concepts>
#include <cstddef>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>

namespace win32
{

inline constexpr DWORD wait_signaled_base = 0x00000000;
inline constexpr DWORD wait_abandoned_base = 0x00000080;
inline constexpr DWORD wait_timeout_value = 0x00000102;
inline constexpr DWORD wait_failed_value = 0xffffffff;

enum class wait_status
{
    signaled,
    timeout,
    abandoned,
};

struct wait_result
{
    wait_status status{};
    size_t index{};

    [[nodiscard]] bool signaled() const noexcept
    {
        return status == wait_status::signaled;
    }

    [[nodiscard]] bool timeout() const noexcept
    {
        return status == wait_status::timeout;
    }

    [[nodiscard]] bool abandoned() const noexcept
    {
        return status == wait_status::abandoned;
    }
};

template <typename T>
concept waitable = requires(const T &object) {
    { object.get() } -> std::convertible_to<HANDLE>;
};

template <waitable T>
[[nodiscard]] wait_result wait_one(const T &object, DWORD timeout_ms)
{
    const DWORD result = ::WaitForSingleObject(object.get(), timeout_ms);
    if (result == wait_signaled_base)
        return {wait_status::signaled, 0};
    if (result == wait_timeout_value)
        return {wait_status::timeout, 0};
    if (result == wait_abandoned_base)
        return {wait_status::abandoned, 0};
    if (result == wait_failed_value)
        win32::throw_last_error();
    throw win32::error::invalid_parameter;
}

namespace details
{

// wait_any 与 wait_all 的唯一 Win32 等待实现。index 只在 wait-any 有意义；
// wait-all 成功时 index 固定为 0，调用方不应依赖具体 index。
[[nodiscard]] inline wait_result wait_multiple(std::span<const HANDLE> handles, bool wait_all, DWORD timeout_ms)
{
    assert(handles.size() <= MAXIMUM_WAIT_OBJECTS);

    const DWORD result = ::WaitForMultipleObjects(static_cast<DWORD>(handles.size()), handles.data(),
                                                  wait_all ? TRUE : FALSE, timeout_ms);
    if (result == wait_timeout_value)
        return {wait_status::timeout, 0};
    if (result == wait_failed_value)
        win32::throw_last_error();

    if (wait_all)
    {
        if (result == wait_signaled_base)
            return {wait_status::signaled, 0};
        if (result >= wait_abandoned_base && result < wait_abandoned_base + handles.size())
            return {wait_status::abandoned, result - wait_abandoned_base};
    }
    else
    {
        if (result >= wait_signaled_base && result < wait_signaled_base + handles.size())
            return {wait_status::signaled, result - wait_signaled_base};
        if (result >= wait_abandoned_base && result < wait_abandoned_base + handles.size())
            return {wait_status::abandoned, result - wait_abandoned_base};
    }

    throw win32::error::invalid_parameter;
}

template <typename Tuple, typename Indices>
struct wait_objects;

template <typename Tuple, size_t... Indices>
struct wait_objects<Tuple, std::index_sequence<Indices...>>
{
    static constexpr bool all_waitable =
        (waitable<std::remove_reference_t<std::tuple_element_t<Indices, Tuple>>> && ...);
    static constexpr size_t count = sizeof...(Indices);
};

template <typename Tuple, size_t... Indices>
[[nodiscard]] wait_result wait_any_impl(const Tuple &args, std::index_sequence<Indices...>)
{
    std::array<HANDLE, sizeof...(Indices)> handles{std::get<Indices>(args).get()...};
    return wait_multiple(std::span<const HANDLE>{handles}, false,
                         static_cast<DWORD>(std::get<sizeof...(Indices)>(args)));
}

template <typename Tuple, size_t... Indices>
[[nodiscard]] wait_result wait_all_impl(const Tuple &args, std::index_sequence<Indices...>)
{
    std::array<HANDLE, sizeof...(Indices)> handles{std::get<Indices>(args).get()...};
    return wait_multiple(std::span<const HANDLE>{handles}, true,
                         static_cast<DWORD>(std::get<sizeof...(Indices)>(args)));
}

} // namespace details

// 等待任意一个句柄；最后一个参数是 DWORD 毫秒超时。
// 返回 signaled 时 index 是第一个被信号化的句柄下标。
template <typename... Args>
    requires(sizeof...(Args) >= 2)
[[nodiscard]] wait_result wait_any(const Args &...args)
{
    static_assert(sizeof...(Args) - 1 <= MAXIMUM_WAIT_OBJECTS, "wait_any exceeds MAXIMUM_WAIT_OBJECTS");

    auto tuple = std::tuple<const Args &...>{args...};
    using object_indices = std::make_index_sequence<sizeof...(Args) - 1>;
    using last_arg = std::remove_cvref_t<std::tuple_element_t<sizeof...(Args) - 1, decltype(tuple)>>;
    static_assert(std::convertible_to<last_arg, DWORD>, "wait_any timeout must be the last argument");
    static_assert(details::wait_objects<decltype(tuple), object_indices>::all_waitable,
                  "wait_any objects must provide get() returning HANDLE");
    return details::wait_any_impl(tuple, object_indices{});
}

// 等待所有句柄；最后一个参数是 DWORD 毫秒超时。
// 成功返回 signaled，index 固定为 0；超时返回 timeout；有 mutex 被放弃时返回 abandoned。
template <typename... Args>
    requires(sizeof...(Args) >= 2)
[[nodiscard]] wait_result wait_all(const Args &...args)
{
    static_assert(sizeof...(Args) - 1 <= MAXIMUM_WAIT_OBJECTS, "wait_all exceeds MAXIMUM_WAIT_OBJECTS");

    auto tuple = std::tuple<const Args &...>{args...};
    using object_indices = std::make_index_sequence<sizeof...(Args) - 1>;
    using last_arg = std::remove_cvref_t<std::tuple_element_t<sizeof...(Args) - 1, decltype(tuple)>>;
    static_assert(std::convertible_to<last_arg, DWORD>, "wait_all timeout must be the last argument");
    static_assert(details::wait_objects<decltype(tuple), object_indices>::all_waitable,
                  "wait_all objects must provide get() returning HANDLE");
    return details::wait_all_impl(tuple, object_indices{});
}

} // namespace win32

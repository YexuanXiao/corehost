#pragma once
#include <span>
#include <string_view>
#include <windows.h>
#include "cstring_view/cstring_view.hpp"

namespace win32
{
using wcstring_view = beman::cstring_view::wcstring_view;
using u16cstring_view = beman::cstring_view::u16cstring_view;

// Windows 上 wchar_t 与 char16_t 同为 16 位且布局一致，视图可以在两者之间
// 零拷贝转接。只用于"调用期间有效"的场景：视图不延长源字符串的生命期。
[[nodiscard]] inline wcstring_view as_wide_view(std::u16string_view text) noexcept
{
    return wcstring_view{reinterpret_cast<const wchar_t *>(text.data()), text.size()};
}

// 直接接收 u"..." 字面量：字面量同时能转 u16string_view 与 u16cstring_view，
// 若不区分会与上面的重载产生歧义。
template <std::size_t N>
[[nodiscard]] inline wcstring_view as_wide_view(const char16_t (&text)[N]) noexcept
{
    return wcstring_view{reinterpret_cast<const wchar_t *>(text), N - 1};
}

[[nodiscard]] inline wcstring_view as_wide_view(u16cstring_view text) noexcept
{
    return wcstring_view{reinterpret_cast<const wchar_t *>(text.c_str()), text.size()};
}

[[nodiscard]] inline u16cstring_view as_u16_view(wcstring_view text) noexcept
{
    return u16cstring_view{reinterpret_cast<const char16_t *>(text.c_str()), text.size()};
}
} // namespace win32

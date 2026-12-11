#pragma once

#include <string>
#include <string_view>
#include "win32/string.hpp"
#include <type_traits>

namespace corehost::utility
{

// Windows and corehost both use a 16-bit code unit. These helpers are pure
// reinterpretation: no temporary string is allocated and no code-unit copy is
// performed. Use as_win32_c_str only when the source view is NUL-terminated
// (a std::u16string or a u"..." literal); use as_win32 for length-delimited
// APIs and as_u16 for data returned by Win32 APIs.
static_assert(sizeof(wchar_t) == sizeof(char16_t), "Win32 wchar_t and char16_t must have the same width");
static_assert(alignof(wchar_t) == alignof(char16_t), "Win32 wchar_t and char16_t alignment must match");

[[nodiscard]] inline std::wstring_view as_win32(std::u16string_view text) noexcept
{
    return {reinterpret_cast<const wchar_t *>(text.data()), text.size()};
}

[[nodiscard]] inline const wchar_t *as_win32_c_str(win32::u16cstring_view text) noexcept
{
    return text.empty() ? L"" : reinterpret_cast<const wchar_t *>(text.data());
}

[[nodiscard]] inline std::u16string_view as_u16(std::wstring_view text) noexcept
{
    return {reinterpret_cast<const char16_t *>(text.data()), text.size()};
}

} // namespace corehost::utility
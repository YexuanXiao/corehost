#pragma once

#include <windows.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "utility/abi_string.hpp"
#include "win32/error.hpp"
#include "win32/string.hpp"

namespace win32
{

[[nodiscard]] inline std::u16string read_environment(win32::u16cstring_view name)
{
    const DWORD required = ::GetEnvironmentVariableW(utility::as_win32_c_str(name), nullptr, 0);
    if (required == 0)
    {
        auto err = win32::get_last_error();
        if (err == win32::error::envvar_not_found)
            return {};
        win32::throw_last_error();
    }

    std::vector<char16_t> buffer(required);
    const DWORD written =
        ::GetEnvironmentVariableW(utility::as_win32_c_str(name), reinterpret_cast<wchar_t *>(buffer.data()), required);
    win32::throw_last_error(written == 0);
    buffer.resize(written);

    while (!buffer.empty() &&
           (buffer.back() == u' ' || buffer.back() == u'\t' || buffer.back() == u'\r' || buffer.back() == u'\n'))
        buffer.pop_back();
    while (!buffer.empty() && (buffer.front() == u' ' || buffer.front() == u'\t'))
        buffer.erase(buffer.begin());
    return std::u16string(buffer.begin(), buffer.end());
}

} // namespace win32
#pragma once

#include "win32/string.hpp"

#include <Windows.h>

#include <cstdint>
#include <limits>
#include <string>

namespace ntpath
{
// Convert an absolute Win32 DOS path into the NT object-manager path used by
// NtCreateFile. Relative, drive-relative and root-relative paths are rejected.
[[nodiscard]] inline std::wstring dos_to_nt_path(win32::wcstring_view path)
{
    constexpr std::wstring_view nt_prefix = L"\\??\\";
    constexpr std::wstring_view nt_unc_prefix = L"\\??\\UNC\\";
    constexpr std::wstring_view extended_prefix = L"\\\\?\\";
    constexpr std::wstring_view extended_unc_prefix = L"\\\\?\\UNC\\";
    constexpr std::wstring_view device_prefix = L"\\\\.\\";
    constexpr std::size_t max_unicode_chars = 332767uz;

    assert(!path.empty());

    std::wstring result;

    if (path.starts_with(extended_unc_prefix))
    {
        result.assign(nt_unc_prefix);
        result.append(path.c_str() + extended_unc_prefix.size(), path.size() - extended_unc_prefix.size());
    }
    else if (path.starts_with(extended_prefix))
    {
        result.assign(nt_prefix);
        result.append(path.c_str() + extended_prefix.size(), path.size() - extended_prefix.size());
    }
    else if (path.starts_with(device_prefix))
    {
        result.assign(nt_prefix);
        result.append(path.c_str() + device_prefix.size(), path.size() - device_prefix.size());
    }
    else if (path.starts_with(L"\\\\"))
    {
        result.assign(nt_unc_prefix);
        result.append(path.c_str() + 2, path.size() - 2);
    }
    else if (path.size() >= 3 && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/'))
    {
        result.assign(nt_prefix);
        result.append(path.c_str(), path.size());
    }

    if (result.size() > max_unicode_chars)
    {
        result.clear();
    }

    return result;
}
} // namespace ntpath

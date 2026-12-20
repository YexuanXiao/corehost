#pragma once

// Worker side for private-mode throughput scenarios:
// - private-mode-dense: repeated short mode sequences plus a 32-parameter set.
// - private-mode-api-alternate: alternates SetConsoleMode (auto-wrap) API sync
//   with WriteConsoleW VT output.

#include "terminal_output_worker.hpp"

#include <cstdio>
#include <string>
#include <string_view>

#include <Windows.h>

namespace bench
{

inline const std::string &private_mode_dense_line()
{
    static const std::string line = [] {
        std::string result;
        for (int i = 0; i < 8; ++i)
        {
            result += "\x1b[?25h\x1b[?25l\x1b[?1000h\x1b[?1000l\x1b[?2004h\x1b[?2004l";
        }
        result += "\x1b[?";
        for (int i = 0; i < 32; ++i)
        {
            if (i != 0)
            {
                result.push_back(';');
            }
            result += (i % 3 == 0) ? "1000" : (i % 3 == 1) ? "1002" : "1003";
        }
        result += "l";
        result += "\r\n";
        return result;
    }();
    return line;
}

inline const std::wstring &private_mode_api_line()
{
    static const std::wstring line = [] {
        std::wstring result;
        for (int i = 0; i < 8; ++i)
        {
            result += L"\x1b[?25h\x1b[?25l\x1b[?1000h\x1b[?1000l\x1b[?2004h\x1b[?2004l";
        }
        result += L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
        result += L"\r\n";
        return result;
    }();
    return line;
}

// --emit-private-mode-dense <target-chars> [marker] [ready] [trigger]
inline int emit_private_mode_dense_to_stdout(size_t target_bytes, const wchar_t *marker, const wchar_t *ready_marker,
                                             const wchar_t *trigger_event_name)
{
    return emit_repeated_output_line(private_mode_dense_line(), target_bytes, marker, ready_marker, trigger_event_name);
}

// --emit-private-mode-api-alternate <target-chars> [marker] [ready] [trigger]
inline int emit_private_mode_api_alternate_to_stdout(size_t target_chars, const wchar_t *marker,
                                                     const wchar_t *ready_marker, const wchar_t *trigger_event_name)
{
    configure_binary_vt_stdout();
    wait_for_output_trigger(ready_marker, trigger_event_name);

    const HANDLE output = ::GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (::GetConsoleMode(output, &mode) == FALSE)
    {
        print_and_abort("GetConsoleMode(output) failed: %lu\n", ::GetLastError());
    }
    mode |= ENABLE_VIRTUAL_TERMINAL_PROCESSING;
    if (::SetConsoleMode(output, mode) == FALSE)
    {
        print_and_abort("SetConsoleMode(output) failed: %lu\n", ::GetLastError());
    }

    const auto &line = private_mode_api_line();
    bool wrap = (mode & ENABLE_WRAP_AT_EOL_OUTPUT) != 0;
    size_t produced = 0;
    while (produced < target_chars)
    {
        wrap = !wrap;
        const DWORD next_mode = wrap ? (mode | ENABLE_WRAP_AT_EOL_OUTPUT) : (mode & ~ENABLE_WRAP_AT_EOL_OUTPUT);
        if (::SetConsoleMode(output, next_mode) == FALSE)
        {
            print_and_abort("SetConsoleMode(output toggle) failed: %lu\n", ::GetLastError());
        }
        DWORD written = 0;
        if (::WriteConsoleW(output, line.data(), static_cast<DWORD>(line.size()), &written, nullptr) == FALSE ||
            written != line.size())
        {
            print_and_abort("WriteConsoleW(output) failed: %lu written=%lu expected=%zu\n", ::GetLastError(), written,
                            line.size());
        }
        produced += line.size();
    }

    if (marker && marker[0] != L'\0')
    {
        const auto marker_bytes = narrow(marker);
        if (std::fwrite(marker_bytes.data(), 1, marker_bytes.size(), stdout) != marker_bytes.size() ||
            std::fflush(stdout) != 0)
        {
            print_and_abort("write output marker failed\n");
        }
    }
    return 0;
}

} // namespace bench

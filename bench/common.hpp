#pragma once

// Common bench utilities shared by the runner, worker modes, and scenarios.
// This header intentionally contains only small value types and thin Win32
// wrappers so higher-level headers can describe their own control flow.

#include "utility/abi_string.hpp"
#include "utility/numeric.hpp"
#include "win32/handle.hpp"
#include "win32/event.hpp"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace bench
{

using corehost::utility::as_u16;
using corehost::utility::as_win32;
using corehost::utility::as_win32_c_str;
using corehost::utility::to_u16_string;

struct scenario_result
{
    std::string host;
    std::string name;
    size_t input_bytes = 0;
    size_t output_bytes = 0;
    double elapsed_ms = 0;
};

// One measured host run. The main process prints this directly or compares two
// host_result values by matching scenarios in order.
struct host_result
{
    std::string label;
    std::vector<scenario_result> scenarios;
};

// Scenario timeout override for debugging: CONPTY_BENCH_TIMEOUT_MS lets a run
// stay attached to a stalled host instead of aborting after the default.
[[nodiscard]] inline std::chrono::milliseconds scenario_timeout(std::chrono::milliseconds fallback)
{
    char buffer[32]{};
    const auto length = ::GetEnvironmentVariableA("CONPTY_BENCH_TIMEOUT_MS", buffer, sizeof(buffer));
    if (length == 0 || length >= sizeof(buffer))
    {
        return fallback;
    }

    char *end = nullptr;
    const auto value = std::strtoull(buffer, &end, 10);
    if (end == buffer || end == nullptr || *end != '\0' || value == 0)
    {
        return fallback;
    }
    return std::chrono::milliseconds{value};
}
// High-resolution wall-clock helpers used around one complete scenario action.
[[nodiscard]] inline int64_t perf_counter()
{
    LARGE_INTEGER value{};
    ::QueryPerformanceCounter(&value);
    return value.QuadPart;
}

[[nodiscard]] inline std::u16string unique_event_name()
{
    std::u16string name = u"Local\\corehost-conpty-bench-";
    name.append(to_u16_string(::GetCurrentProcessId()));
    name.push_back(u'-');
    name.append(to_u16_string(perf_counter()));
    return name;
}

[[nodiscard]] inline int64_t perf_frequency()
{
    LARGE_INTEGER value{};
    ::QueryPerformanceFrequency(&value);
    return value.QuadPart;
}

[[nodiscard]] inline double elapsed_ms(int64_t begin, int64_t end)
{
    return static_cast<double>(end - begin) * 1000.0 / static_cast<double>(perf_frequency());
}

[[noreturn]] inline void print_and_abort(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
    std::exit(1);
}

// UTF-16 command-line/path text to UTF-8 result labels and worker markers.
[[nodiscard]] inline std::string narrow(std::u16string_view value)
{
    if (value.empty())
        return {};

    const auto wide = as_win32(value);
    const int required =
        ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (required <= 0)
    {
        print_and_abort("WideCharToMultiByte(size) failed: %lu\n", ::GetLastError());
    }

    std::string result(static_cast<size_t>(required), '\0');
    const int written = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), result.data(),
                                              required, nullptr, nullptr);
    if (written != required)
    {
        print_and_abort("WideCharToMultiByte(data) failed: %lu\n", ::GetLastError());
    }
    return result;
}

// Command-line arguments arrive as wchar_t from the ABI; reinterpret them at the
// call boundary instead of owning a wide string.
[[nodiscard]] inline std::string narrow(const wchar_t *value)
{
    return narrow(as_u16(value));
}

// UTF-8 labels/markers to UTF-16 command-line arguments.
[[nodiscard]] inline std::u16string widen(std::string_view value)
{
    if (value.empty())
        return {};

    const int required = ::MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (required <= 0)
    {
        print_and_abort("MultiByteToWideChar(size) failed: %lu\n", ::GetLastError());
    }

    std::u16string result(static_cast<size_t>(required), u'\0');
    const int written = ::MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                                              reinterpret_cast<wchar_t *>(result.data()), required);
    if (written != required)
    {
        print_and_abort("MultiByteToWideChar(data) failed: %lu\n", ::GetLastError());
    }
    return result;
}

// Write a full terminal input payload to the PTY input pipe. Short writes are
// retried; failure means the host or child side closed the input path.
inline void write_all(HANDLE pipe, std::string_view bytes)
{
    while (!bytes.empty())
    {
        DWORD written = 0;
        const auto chunk = static_cast<DWORD>(std::min<size_t>(bytes.size(), 64 * 1024));
        if (!::WriteFile(pipe, bytes.data(), chunk, &written, nullptr))
        {
            print_and_abort("WriteFile(pty input) failed: %lu\n", ::GetLastError());
        }
        if (written == 0)
        {
            print_and_abort("WriteFile(pty input) wrote zero bytes\n");
        }
        bytes.remove_prefix(written);
    }
}

// Quote one CreateProcess command-line argument. Callers build complete command
// lines from already separated executable/argument strings.
[[nodiscard]] inline std::u16string quote(std::u16string_view value)
{
    std::u16string result;
    result.reserve(value.size() + 2);
    result.push_back(u'"');
    result.append(value);
    result.push_back(u'"');
    return result;
}

// Path to the currently running conpty_bench executable. Worker scenarios use
// this to start the same binary in helper modes.
[[nodiscard]] inline std::u16string current_exe_path()
{
    std::u16string path;
    path.resize_and_overwrite(32768, [](char16_t *buffer, size_t capacity) noexcept {
        return static_cast<size_t>(
            ::GetModuleFileNameW(nullptr, reinterpret_cast<wchar_t *>(buffer), static_cast<DWORD>(capacity)));
    });
    return path;
}

// Human-readable host label used in RESULT rows.
[[nodiscard]] inline std::string label_from_path(std::u16string_view path)
{
    return narrow(std::filesystem::path{path}.filename().u16string());
}

[[nodiscard]] inline std::string label_from_path(const wchar_t *path)
{
    return label_from_path(as_u16(path));
}

// Validate user-provided host paths before creating worker directories.
inline void validate_host_path(const wchar_t *path)
{
    const DWORD attributes = ::GetFileAttributesW(path);
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY))
    {
        print_and_abort("invalid host path failed: %lu\n",
                        attributes == INVALID_FILE_ATTRIBUTES ? ::GetLastError() : ERROR_DIRECTORY);
    }
}

} // namespace bench

#include "diagnostic_report.hpp"

#include <windows.h>
#include <share.h>
#include <cstdio>
#include <string_view>
#include "win32/string.hpp"
#include "utility/file_handle.hpp"
#include "utility/temp_path.hpp"

namespace diagnostic_report
{

[[nodiscard]] const wchar_t *wide_text(win32::u16cstring_view text) noexcept
{
    return reinterpret_cast<const wchar_t *>(text.c_str());
}

[[nodiscard]] unsigned long long current_process_creation_unix_time() noexcept
{
    FILETIME creation_time{};
    FILETIME exit_time{};
    FILETIME kernel_time{};
    FILETIME user_time{};
    if (!::GetProcessTimes(::GetCurrentProcess(), &creation_time, &exit_time, &kernel_time, &user_time))
        return 0;

    ULARGE_INTEGER ticks{};
    ticks.LowPart = creation_time.dwLowDateTime;
    ticks.HighPart = creation_time.dwHighDateTime;

    constexpr unsigned long long windows_to_unix_epoch_100ns = 116444736000000000ULL;
    if (ticks.QuadPart < windows_to_unix_epoch_100ns)
        return 0;

    return (ticks.QuadPart - windows_to_unix_epoch_100ns) / 10000000ULL;
}

std::u16string make_report_path() noexcept
{
    auto path = utility::temp_directory();
    if (path.empty())
        return {};

    const auto process_start_time = current_process_creation_unix_time();
    if (process_start_time == 0)
        return {};

    constexpr std::size_t max_timestamp_digits = 20;
    constexpr std::size_t max_pid_digits = 10;
    constexpr auto prefix = std::u16string_view{u"corehost_report_"};
    constexpr auto suffix = std::u16string_view{u".log"};
    constexpr std::size_t max_filename_chars =
        prefix.size() + max_timestamp_digits + 1 + max_pid_digits + suffix.size();

    const auto filename_offset = path.size();
    path.resize(filename_offset + max_filename_chars + 1);

    const int filename_chars =
        std::swprintf(reinterpret_cast<wchar_t *>(path.data() + filename_offset), max_filename_chars + 1,
                      reinterpret_cast<const wchar_t *>(u"corehost_report_%llu_%010u.log"), process_start_time,
                      ::GetCurrentProcessId());
    if (filename_chars < 0 || static_cast<std::size_t>(filename_chars) > max_filename_chars)
        return {};

    path.resize(filename_offset + static_cast<std::size_t>(filename_chars));
    return path;
}

std::u16string write_connect_report(win32::u16cstring_view reason, DWORD client_pid, DWORD process_group_id,
                                    DWORD show_window, DWORD startup_flags, bool window_visible, bool console_app,
                                    win32::u16cstring_view command_line) noexcept
{
    auto path = make_report_path();
    if (path.empty())
        return {};

    utility::file_handle file{::_wfsopen(reinterpret_cast<const wchar_t *>(path.c_str()),
                                         reinterpret_cast<const wchar_t *>(u"w, ccs=UTF-8"), _SH_DENYNO)};
    if (!file.valid())
        return {};

    std::fwprintf(file.get(), reinterpret_cast<const wchar_t *>(u"%.*ls\n"), static_cast<int>(reason.size()),
                  wide_text(reason));
    std::fwprintf(file.get(), reinterpret_cast<const wchar_t *>(u"ClientPid: %lu\n"), client_pid);
    std::fwprintf(file.get(), reinterpret_cast<const wchar_t *>(u"ProcessGroupId: %lu\n"), process_group_id);
    std::fwprintf(file.get(), reinterpret_cast<const wchar_t *>(u"CommandLine: %.*ls\n"),
                  static_cast<int>(command_line.size()), wide_text(command_line));
    std::fwprintf(file.get(), reinterpret_cast<const wchar_t *>(u"ShowWindow: %lu\n"), show_window);
    std::fwprintf(file.get(), reinterpret_cast<const wchar_t *>(u"StartupFlags: 0x%08lx\n"), startup_flags);
    std::fwprintf(file.get(), reinterpret_cast<const wchar_t *>(u"WindowVisible: %u\n"), window_visible ? 1u : 0u);
    std::fwprintf(file.get(), reinterpret_cast<const wchar_t *>(u"ConsoleApp: %u\n"), console_app ? 1u : 0u);
    return path;
}

std::u16string write_elevated_terminal_blocked(win32::u16cstring_view reason, DWORD client_pid, DWORD process_group_id,
                                               DWORD show_window, DWORD startup_flags, bool window_visible,
                                               bool console_app, win32::u16cstring_view command_line) noexcept
{
    return write_connect_report(reason, client_pid, process_group_id, show_window, startup_flags, window_visible,
                                console_app, command_line);
}

std::u16string write_no_default_terminal(win32::u16cstring_view reason, DWORD client_pid, DWORD process_group_id,
                                         DWORD show_window, DWORD startup_flags, bool window_visible, bool console_app,
                                         win32::u16cstring_view command_line) noexcept
{
    return write_connect_report(reason, client_pid, process_group_id, show_window, startup_flags, window_visible,
                                console_app, command_line);
}

} // namespace diagnostic_report
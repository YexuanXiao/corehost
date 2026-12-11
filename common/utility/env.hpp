#pragma once
#include <windows.h>
#include <array>
#include <string>
#include <string_view>
#include "win32/handle.hpp"
#include "win32/string.hpp"
#include "utility/abi_string.hpp"
#include "utility/notification.hpp"

namespace env
{
namespace detail
{

[[nodiscard]] inline std::u16string file_uri_from_path(std::u16string_view path) noexcept
{
    constexpr auto prefix = std::u16string_view{u"file:///"};
    std::u16string uri;
    uri.reserve(prefix.size() + path.size());
    uri.append(prefix);
    for (char16_t ch : path)
    {
        if (ch == u'\\')
            uri.push_back(u'/');
        else
            uri.push_back(ch);
    }
    return uri;
}

} // namespace detail

// ──────────────────────────────────────────────────────────
// UAC 提升检测
//
// 当控制台程序通过 UAC 提升 (sudo / runas) 启动时：
//   - conhost 进程主令牌为 High IL (管理员完整性级别)
//   - Windows 同时维护一个"链接令牌" (Linked Token)，即提升前
//     原始用户的 Medium IL 令牌
// ──────────────────────────────────────────────────────────
[[nodiscard]] inline bool is_elevated() noexcept
{
    TOKEN_ELEVATION elev{};
    DWORD sz = sizeof(elev);
    if (!::GetTokenInformation(::GetCurrentProcessToken(), TokenElevation, &elev, sz, &sz) || !elev.TokenIsElevated)
        return false;

    return true;
}

inline void show_elevated_notification(std::u16string_view report_path) noexcept
{
    if (!report_path.empty())
    {
        const auto report_uri = detail::file_uri_from_path(report_path);
        const std::array actions{
            notification::action{u"Open report", win32::u16cstring_view{report_uri.c_str(), report_uri.size()}},
        };
        notification::send(u"Execution blocked by security policy",
                           u"CoreHost cannot start the default terminal for an elevated process. A diagnostic report "
                           u"was written to the temporary directory.",
                           actions);
        return;
    }

    notification::send(u"Execution blocked by security policy",
                       u"CoreHost cannot start the default terminal for an elevated process. Please start the "
                       u"terminal as an administrator and then run the program.");
}

inline void show_not_found_notification(std::u16string_view report_path) noexcept
{
    constexpr notification::action store_action{
        u"Install Terminal",
        u"ms-windows-store://pdp/?ProductId=9N0DX20HK701",
    };

    if (!report_path.empty())
    {
        const auto report_uri = detail::file_uri_from_path(report_path);
        const std::array actions{
            store_action,
            notification::action{u"Open report", win32::u16cstring_view{report_uri.c_str(), report_uri.size()}},
        };
        notification::send(u"No terminal available",
                           u"No default terminal application was found. A diagnostic report was written to the "
                           u"temporary directory.",
                           actions);
        return;
    }

    notification::send(u"No terminal available",
                       u"No default terminal application was found. Install Windows Terminal to restore default "
                       u"terminal support.",
                       std::span{&store_action, 1});
}

inline void send_launch_failure(win32::u16cstring_view command_line) noexcept
{
    constexpr std::u16string_view head = u"Failed to start the program:";
    constexpr std::u16string_view tail = u"\nPlease check whether the file is correct.";

    try
    {
        std::u16string body;
        body.reserve(head.size() + command_line.size() + tail.size());
        body.append(head);
        body.append(command_line.data(), command_line.size());
        body.append(tail);
        notification::send(u"CoreHost", win32::u16cstring_view{body.c_str(), body.size()});
    }
    catch (...)
    {
    }
}
} // namespace env

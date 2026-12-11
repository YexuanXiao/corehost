#pragma once

#include "libcoreio/condrv_io.hpp"
#include "libcoreio/console_server_msg.hpp"
#include "IConsoleHandoff.h"
#include "ITerminalHandoff.h"
#include "ntapi/condrv.hpp"
#include "os/Console/conmsgl1.h"
#include "utility/log.hpp"
#include "win32/error.hpp"
#include "win32/handle.hpp"

#include <Windows.h>

#include <algorithm>
#include <cstring>
#include <span>
#include <utility>

namespace corehost::comserver
{

// Builds the descriptor-only io_msg carried by CONSOLE_PORTABLE_ATTACH_MSG.
// The body is intentionally empty; callers that need the CONNECT payload use
// read_connect_message below.
[[nodiscard]] inline coreio::io_msg make_connect_msg(PCCONSOLE_PORTABLE_ATTACH_MSG msg) noexcept
{
    coreio::io_msg m{};
    m.descriptor.Identifier.LowPart = msg->IdLowPart;
    m.descriptor.Identifier.HighPart = msg->IdHighPart;
    m.descriptor.Process = static_cast<decltype(m.descriptor.Process)>(msg->Process);
    m.descriptor.Object = static_cast<decltype(m.descriptor.Object)>(msg->Object);
    m.descriptor.Function = msg->Function;
    m.descriptor.InputSize = msg->InputSize;
    m.descriptor.OutputSize = msg->OutputSize;
    return m;
}

[[nodiscard]] inline CONSOLE_SERVER_MSG read_connect_message(win32::handle_view server,
                                                             PCCONSOLE_PORTABLE_ATTACH_MSG attach_msg)
{
    const auto connect_io = make_connect_msg(attach_msg);
    CONSOLE_SERVER_MSG info{};
    coreio::read_input(server, connect_io.descriptor.Identifier, 0,
                       std::span<BYTE>{reinterpret_cast<BYTE *>(&info), sizeof(info)});
    return info;
}

// STARTUPINFO.wShowWindow 只有在 STARTF_USESHOWWINDOW 置位时有效。原版
// Settings::ApplyStartupInfo 在未置位时保留默认值 SW_SHOWNORMAL。
[[nodiscard]] inline WORD connect_show_window(const CONSOLE_SERVER_MSG &connect_info) noexcept
{
    return (connect_info.StartupFlags & STARTF_USESHOWWINDOW) ? connect_info.ShowWindow : SW_SHOWNORMAL;
}

// 把 CONNECT 消息复制进 io_msg，并记录客户端进程和初始字符尺寸。终端移交和
// 窗口移交都需要这份信息。
inline coreio::io_msg make_connect_result(const CONSOLE_SERVER_MSG &connect_info,
                                          PCCONSOLE_PORTABLE_ATTACH_MSG attach_msg)
{
    auto connect = make_connect_msg(attach_msg);
    const auto copy_size = std::min<std::size_t>(sizeof(connect.body), sizeof(connect_info));
    std::memcpy(connect.body, &connect_info, copy_size);
    connect.descriptor.InputSize = static_cast<ULONG>(copy_size);
    return connect;
}

// 记录 CONNECT 里的初始字符尺寸和客户端 pid。result 可以是 handoff_result
// 或 window_handoff_result，只要提供对应字段。
template <typename Host>
inline void apply_connect_size(Host &result, const CONSOLE_SERVER_MSG &connect_info) noexcept
{
    if (connect_info.ScreenBufferSize.X > 0 && connect_info.ScreenBufferSize.Y > 0)
    {
        result.size = interop::from_console_size(
            interop::win32::coord{connect_info.ScreenBufferSize.X, connect_info.ScreenBufferSize.Y});
    }
}

// 打开发起 CONNECT 的控制台客户端进程。WT 会持有这个句柄等待客户端退出，
// 并可能需要 SET_INFORMATION 权限做 QoS 调整。
[[nodiscard]] inline win32::handle open_client_process(PCCONSOLE_PORTABLE_ATTACH_MSG attach_msg)
{
    auto client_pid = static_cast<DWORD>(attach_msg->Process);
    win32::handle client{::OpenProcess(
        PROCESS_QUERY_INFORMATION | PROCESS_SET_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, client_pid)};
    win32::throw_last_error(!client.valid());
    LOG("client process opened pid=%lu handle=%p", client_pid, client.get());
    return client;
}

} // namespace corehost::comserver

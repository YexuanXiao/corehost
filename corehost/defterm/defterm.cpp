#include "defterm.hpp"

#include "libconfig/default_console_size.hpp"
#include "defterm/defterm_app.hpp"
#include "libconfig/registry_config.hpp"
#include "libcoreio/win32_transport.hpp"
#include "connect_policy.hpp"
#include "utility/diagnostic_report.hpp"
#include "win32/string.hpp"
#include "handoff_session.hpp"
#include "terminal_handoff.hpp"

#include "libcoreio/condrv_io.hpp"
#include "libcoreio/console_server_msg.hpp"
#include "os/Console/conmsgl1.h"

#include <cassert>
#include <limits>
#include "utility/env.hpp"
#include "utility/notification.hpp"
#include "utility/log.hpp"
#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/wait.hpp"
#ifdef COREHOST_WINDOW
#include "window/window_connected.hpp"
#endif

#include <cassert>
#include <cstdint>
#include <utility>

namespace corehost::defterm

{

enum class connect_decision : std::uint8_t
{
    none,
    start_terminal,
    open_window,
};

// 处理首条 CONNECT。返回 none 表示交给本地服务路径（defterm_app），
// 其余值表示这条 CONNECT 已经处理完。
[[nodiscard]] connect_decision handle_connect(win32::handle_view server, win32::handle_view input_event,
                                              coreio::io_msg &message)
{
    const auto client_pid = static_cast<DWORD>(message.descriptor.Process);
    const auto *info = coreio::server_info(message);
    if (info == nullptr || !should_start_terminal_window(*info, false))
    {
        return connect_decision::none;
    }

    // 注意：这里不在移交前登记。终端接手后由它自己登记；若移交失败还要在
    // 本进程里接管（窗口回退或断开），那时才登记——保证每条路径只登记一次。
    const auto elevated = env::is_elevated();
    if (!elevated && try_terminal_handoff(server, input_event, make_portable_attach_msg(message), client_pid))
    {
        LOG("defterm: terminal handoff completed");
        return connect_decision::start_terminal;
    }

#ifdef COREHOST_WINDOW
    // 本构建自带窗口：移交不成（提升进程，或没有终端接受）时由自己的窗口接管，
    // 不需要也不应该再发"无法打开默认终端"的通知——那会让用户以为启动失败了。
    // 窗口 app 构造后会登记内核的输入事件（本路径尚未登记）。
    LOG("defterm: opening own window (elevated=%d)", elevated ? 1 : 0);
    return connect_decision::open_window;
#else
    // 无法移交（提升进程，或没有终端接受）：先告诉用户，否则窗口不出现也没有提示。
    const auto command_line = query_process_command_line(client_pid);
    const DWORD process_group_id = info->ProcessGroupId != 0 ? info->ProcessGroupId : client_pid;
    const auto wide_command_line = win32::u16cstring_view{command_line.c_str(), command_line.size()};
    if (elevated)
    {
        notification::show_elevated_notification(diagnostic_report::write_elevated_terminal_blocked(
            u"CoreHost could not open the default terminal for an elevated console process; start Windows Terminal "
            u"as administrator and run the command again.",
            client_pid, process_group_id, info->ShowWindow, info->StartupFlags, info->WindowVisible, info->ConsoleApp,
            wide_command_line));
    }
    else
    {
        notification::show_not_found_notification(diagnostic_report::write_no_default_terminal(
            u"CoreHost could not find a default terminal application that accepted the console handoff; install "
            u"Windows Terminal or configure a default terminal and run the command again.",
            client_pid, process_group_id, info->ShowWindow, info->StartupFlags, info->WindowVisible, info->ConsoleApp,
            wide_command_line));
    }

    // 不接受一个无法显示的控制台：登记输入事件后完成 CONNECT 并关闭 \Input/\Output，
    // 客户端因此被正常唤醒并静默退出，而不是被硬切断。
    win32::handle input;
    win32::handle output;
    coreio::accept_connection(server, message, input, output);
    coreio::complete_io(server, message.complete, coreio::completion_notification);
    return connect_decision::start_terminal;
#endif
}

void defterm_entry(std::uintptr_t condrv_handle)
{
    assert(condrv_handle != 0);
    const auto config = config::load_config_from_registry();
    auto server = win32::handle{reinterpret_cast<HANDLE>(condrv_handle)};
    auto input_event = win32::event{win32::create_tag, true, false};

    // 入口登记一次，之后移交/窗口回退/本地服务全部复用
    // 这一个事件（内核在构造时接收它并用于唤醒客户端）。
    coreio::set_server_info(server.view(), input_event.view());

    coreio::io_msg message{};
    for (;;)
    {
        const auto result = coreio::read_io_try(server.view(), nullptr, message);
        if (result == coreio::read_io_result::disconnected)
        {
            return;
        }
        if (result == coreio::read_io_result::no_message)
        {
            (void)win32::wait_one(input_event.view(), INFINITE);
            continue;
        }
        if (result != coreio::read_io_result::got_message)
        {
            return;
        }

        if (message.descriptor.Function != CONSOLE_IO_CONNECT)
        {
            coreio::prepare_completion(message);
            coreio::complete_io(server.view(), message.complete, coreio::completion_notification);
            continue;
        }

        const auto decision = handle_connect(server.view(), input_event.view(), message);
        if (decision == connect_decision::start_terminal)
        {
            return;
        }
        coreio::process_registry processes;
#ifdef COREHOST_WINDOW
        if (decision == connect_decision::open_window)
        {
            corehost::window::window_connected_entry(server.view(), processes, message, config, input_event.view(),
                                                     corehost::window::local_console_control{});
            return;
        }
#endif
        win32::event transport_stop_event{win32::create_tag, true, false};
        coreio::win32_transport transport{server.view(), input_event.view(), transport_stop_event.view()};
        defterm_app app{transport,
                        processes,
                        server.view(),
                        &message,
                        config::default_console_size,
                        config.console.text_measurement,
                        config.console.ambiguous_is_wide,
                        input_event.view()};
        corehost::defterm::defterm_app<coreio::win32_transport>::shutdown_guard guard{app};
        app.run();
        return;
    }
}

} // namespace corehost::defterm

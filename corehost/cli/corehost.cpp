// corehost（非窗口版本）的入口。
//
// 这份构建没有窗口，因此它只服务三种形态：
//   * --headless：被终端 GUI 当作 ConPTY 后端拉起，负责控制台本身；
//   * COM server（-Embedding）：默认终端握手，CONNECT 已由 inbox conhost 受理，
//     沿用交上来的 \Input/\Output 句柄接管会话；
//   * client：自己开一个新控制台并启动目标程序，把渲染交给系统。
//
// 窗口版专有的 defterm 和 --window 形态不在这里。

#include <Windows.h>

#include <string>
#include <utility>

#include "console_arguments.hpp"
#include "libcoreio/process_registry.hpp"
#include "libinterop/cell_geometry.hpp"
#include "launch_target.hpp"
#include "libconfig/registry_config.hpp"

#include "client/client.hpp"
#include "comserver/comserver.hpp"
#include "libcoreio/condrv_io.hpp"
#include "libcorepty/conpty.hpp"
#include "shell/shell.hpp"
#include "utility/abi_string.hpp"
#include "utility/crtdbg.hpp"
#include "utility/log.hpp"
#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/string.hpp"

int __stdcall wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int)
{
    utility::suppress_crt_error_dialogs();
    corehost::log::initialize_log();
    LOG("corehost process start, cmdline=%ls", ::GetCommandLineW());

    const auto command_line_view = corehost::utility::as_u16(std::wstring_view{::GetCommandLineW()});
    const auto command_line = win32::u16cstring_view{command_line_view.data(), command_line_view.size()};
    const auto args = corehost::cli::console_arguments{command_line};

    if (args.com_server())
    {
        // 非窗口版本只有这一种 COM 形态：out-of-proc 握手，CONNECT 已经由 inbox
        // conhost 受理过，\Input/\Output 直接沿用交上来的那对句柄。
        // 窗口版的 --window 形态（window_com_server_entry）不在这里。
        auto handoff = corehost::comserver::com_server_entry();
        if (!handoff.server.valid())
        {
            LOG("COM handoff failed");
            return 0;
        }

        corehost::corepty::conpty_handoff_entry(
            handoff.server.view(), handoff.processes, handoff.event.view(), handoff.condrv_input.view(),
            handoff.condrv_output.view(), handoff.vt_in.view(), handoff.vt_out.view(), handoff.signal.view(),
            handoff.size, false, corehost::config::text_measurement::graphemes, true);
        return 0;
    }

    if (args.is_headless())
    {
        auto server = win32::handle::from_uintptr(args.server_handle());
        auto input_event = win32::event{win32::create_tag, true, false};
        auto event = win32::handle{input_event.release()};
        // 入口负责登记：conpty_app 只采用这个事件。
        corehost::coreio::process_registry processes;
        corehost::coreio::set_server_info(server.view(), event.view());

        win32::handle signal;
        if (const auto signal_handle = args.signal_handle(); signal_handle != 0)
        {
            signal = win32::handle::from_uintptr(signal_handle);
        }

        corehost::corepty::conpty_entry(server.view(), processes, event.view(),
                                        win32::handle_view{::GetStdHandle(STD_INPUT_HANDLE)},
                                        win32::handle_view{::GetStdHandle(STD_OUTPUT_HANDLE)}, signal.view(),
                                        corehost::interop::to_cell_extent(args.width(), args.height()),
                                        args.inherit_cursor(), args.text_measurement(), args.ambiguous_is_wide());
        // conpty_entry 返回就表示会话结束，进程应当退出。
        return 0;
    }

    // 余下的形态就是 client：开一个新控制台并启动目标程序。
    auto config = corehost::config::load_config_from_registry();
    corehost::cli::launch_target target{args.client_command_line(), std::move(config.launch), args.working_directory()};
    corehost::client::client_entry(target.title, std::move(target.command_line), target.working_directory);
    return 0;
}

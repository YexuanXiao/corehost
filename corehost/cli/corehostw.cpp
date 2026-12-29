#include <Windows.h>
#include <string>
#include <utility>
#include "shell/shell.hpp"
#include "utility/abi_string.hpp"
#include "win32/string.hpp"
#include "utility/welcome_info.hpp"
#include "utility/crtdbg.hpp"
#include "utility/log.hpp"
#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "console_arguments.hpp"
#include "startup_debug_delay.hpp"
#include "libcoreio/process_registry.hpp"
#include "libinterop/cell_geometry.hpp"
#include "libcoreio/condrv_io.hpp"
#include "comserver/comserver.hpp"
#include "defterm/defterm.hpp"
#include "libcorepty/conpty.hpp"
#include "window/window.hpp"
#include "window/window_connected.hpp"
#include "comserver/window_comserver.hpp"
#include "libconfig/registry_config.hpp"
#include "launch_target.hpp"
#include "win32/command_line.hpp"

int __stdcall wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int)
{
    utility::suppress_crt_error_dialogs();
    corehost::log::initialize_log();
    LOG("corehost process start, cmdline=%ls", ::GetCommandLineW());
    corehost::cli::apply_startup_debug_delay();

    const auto command_line = corehost::utility::as_u16(win32::wcstring_view{::GetCommandLineW()});
    const auto args = corehost::cli::console_arguments{command_line};

    if (args.com_server())
    {
        if (args.window())
        {
            auto handoff = corehost::comserver::window_com_server_entry();
            if (!handoff.server.valid())
            {
                LOG("COM window handoff failed");
                return 0;
            }
            const auto config = corehost::config::load_config_from_registry();
            corehost::window::window_connected_entry(
                handoff.server.view(), handoff.processes, handoff.connect, config, handoff.event.view(),
                corehost::window::handoff_console_control{std::move(handoff.signal)});
            return 0;
        }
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

    if (const auto handle = args.condrv_handle(); handle != 0)
    {
        corehost::defterm::defterm_entry(handle);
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
        // headless 是完整的一条入口：conpty_entry 返回就表示会话结束，进程应当退出。
        // 缺这个 return 会继续落到下面的窗口入口，于是 ConPTY 结束后进程还活着
        // （终端 GUI 关掉但 corehost 残留）。
        return 0;
    }

    auto config = corehost::config::load_config_from_registry();
    if (args.client_command_line().empty() && !welcome_info::disabled())
    {
        auto chconfig_path = shell::get_module_dir_path();
        chconfig_path.append(u"chconfig.exe");
        config.launch.default_shell_path.clear();
        win32::append_quoted_argument(config.launch.default_shell_path, chconfig_path);
    }
    corehost::cli::launch_target target{args.client_command_line(), std::move(config.launch),
                                        args.starting_directory()};
    corehost::window::window_entry(target.title, std::move(target.command_line), target.starting_directory, config);
    return 0;
}

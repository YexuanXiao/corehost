#include <Windows.h>
#include <string>
#include <utility>
#include "shell/shell.hpp"
#include "utility/abi_string.hpp"
#include "win32/string.hpp"
#include "utility/crtdbg.hpp"
#include "utility/log.hpp"
#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "console_arguments.hpp"
#include "libcoreio/condrv_io.hpp"
#include "comserver/comserver.hpp"
#include "defterm/defterm.hpp"
#include "libcorepty/conpty.hpp"
#include "window/window.hpp"
#include "window/window_connected.hpp"
#include "comserver/window_comserver.hpp"
#include "registry_config.hpp"
#include "launch_target.hpp"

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
        if (args.window())
        {
            auto handoff = corehost::comserver::window_com_server_entry();
            if (!handoff.server.valid())
            {
                LOG("COM window handoff failed");
                return 0;
            }
            const auto config = corehost::config::load_config_from_registry();
            win32::event input_event{win32::create_tag, true, false};
            corehost::coreio::set_server_info(handoff.server.view(), input_event.view());
            corehost::window::window_connected_entry(handoff.server.view(), handoff.connect, handoff.width,
                                                     handoff.height, config, input_event.view());
            return 0;
        }
        auto handoff = corehost::comserver::com_server_entry();
        if (!handoff.server.valid())
        {
            LOG("COM handoff failed");
            return 0;
        }

        corehost::corepty::conpty_handoff_entry(
            handoff.server.view(), handoff.event.view(), handoff.condrv_input.view(), handoff.condrv_output.view(),
            handoff.vt_in.view(), handoff.vt_out.view(), std::move(handoff.signal), handoff.width, handoff.height,
            handoff.client_process_id, false, corehost::config::text_measurement::graphemes, true);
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
        corehost::coreio::set_server_info(server.view(), event.view());

        win32::handle signal;
        if (const auto signal_handle = args.signal_handle(); signal_handle != 0)
        {
            signal = win32::handle::from_uintptr(signal_handle);
        }

        corehost::corepty::conpty_entry(
            server.view(), event.view(), win32::handle_view{::GetStdHandle(STD_INPUT_HANDLE)},
            win32::handle_view{::GetStdHandle(STD_OUTPUT_HANDLE)}, std::move(signal), args.width(), args.height(),
            args.inherit_cursor(), args.text_measurement(), args.ambiguous_is_wide());
        // headless 是完整的一条入口：conpty_entry 返回就表示会话结束，进程应当退出。
        // 缺这个 return 会继续落到下面的窗口入口，于是 ConPTY 结束后进程还活着
        // （终端 GUI 关掉但 corehost 残留）。
        return 0;
    }

    auto config = corehost::config::load_config_from_registry();
    auto target = corehost::cli::resolve_launch(args.client_command_line(), config.launch);
    corehost::window::window_entry(target.title, std::move(target.command_line), config);
    return 0;
}
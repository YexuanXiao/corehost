#include "window_connected.hpp"

#include "libcoreio/console_server_msg.hpp"
#include "libcoreio/win32_transport.hpp"
#include "libcorewindow/real_window_app.hpp"
#include "libcorewindow/window_initializer.hpp"
#include "os/Console/conmsgl1.h"
#include "utility/log.hpp"
#include "win32/com_apartment.hpp"
#include "win32/event.hpp"

#include <cassert>
#include <limits>
#include <utility>

namespace corehost::window
{

namespace
{

template <typename Control>
void connected_entry(win32::handle_view server, coreio::process_registry &processes, coreio::io_msg &initial_connect,
                     const config::corehost_config &config, win32::handle_view input_event, Control control)
{
    win32::event server_event{win32::create_tag, true, false};
    win32::event transport_stop_event{win32::create_tag, true, false};
    coreio::win32_transport transport{server, server_event.view(), transport_stop_event.view()};
    window_launch_options launch;
    // 只读 CONNECT body 里与窗口放置有关的启动标志；尺寸与标题由 app 在
    // 登记之后从 body 应用，窗口在 start() 里才创建。
    if (const auto *info = coreio::server_info(initial_connect))
    {
        if ((info->StartupFlags & STARTF_USEPOSITION) != 0)
        {
            launch.use_position = true;
            launch.x = info->WindowOrigin.X;
            launch.y = info->WindowOrigin.Y;
        }
        if ((info->StartupFlags & STARTF_USESHOWWINDOW) != 0)
        {
            launch.use_show_window = true;
            launch.show_window = info->ShowWindow;
        }
    }
    assert(config.console.initial_cols <= static_cast<std::uint32_t>(std::numeric_limits<short>::max()));
    assert(config.console.initial_rows <= static_cast<std::uint32_t>(std::numeric_limits<short>::max()));
    const auto initial_columns = static_cast<short>(config.console.initial_cols);
    const auto initial_rows = static_cast<short>(config.console.initial_rows);
    // client 退出后窗口标题要写成 "标题 (client exited: ...)"，所以初始标题必须
    // 来自 CONNECT body，而不是空串。
    const auto initial_title = connected_window_title(initial_connect);
    win32::com_apartment apartment{COINIT_APARTMENTTHREADED};
    real_window_app<coreio::win32_transport, Control, connect_initializer> app{transport,
                                                                               processes,
                                                                               server,
                                                                               connect_initializer{initial_connect},
                                                                               initial_columns,
                                                                               initial_rows,
                                                                               config,
                                                                               launch,
                                                                               initial_title,
                                                                               input_event,
                                                                               std::move(control)};
    typename decltype(app)::shutdown_guard guard{app};
    LOG2("window connected entry start");
    app.start();
    app.wait();
    LOG2("window connected entry done");
}

} // namespace

template <typename Control>
void window_connected_entry(win32::handle_view server, coreio::process_registry &processes,
                            coreio::io_msg &initial_connect, const config::corehost_config &config,
                            win32::handle_view input_event, Control control)
{
    connected_entry(server, processes, initial_connect, config, input_event, std::move(control));
}

// 两个控制事件策略由调用方在编译期选择；不在头文件里暴露 connected_entry。
template void window_connected_entry<local_console_control>(win32::handle_view, coreio::process_registry &,
                                                            coreio::io_msg &, const config::corehost_config &,
                                                            win32::handle_view, local_console_control);
template void window_connected_entry<handoff_console_control>(win32::handle_view, coreio::process_registry &,
                                                              coreio::io_msg &, const config::corehost_config &,
                                                              win32::handle_view, handoff_console_control);

} // namespace corehost::window

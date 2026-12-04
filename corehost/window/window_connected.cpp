#include "window_connected.hpp"

#include "console_server_msg.hpp"
#include "libcoreio/win32_transport.hpp"
#include "libcorewindow/real_window_app.hpp"
#include "os/Console/conmsgl1.h"
#include "utility/log.hpp"
#include "win32/com_apartment.hpp"
#include "win32/event.hpp"

#include <cassert>

namespace corehost::window
{

void window_connected_entry(win32::handle_view server, coreio::io_msg &initial_connect, short width, short height,
                            const config::corehost_config &config, win32::handle_view input_event)
{
    win32::event server_event{win32::create_tag, true, false};
    win32::event transport_stop{win32::create_tag, true, false};
    coreio::win32_transport transport{server, server_event.view(), transport_stop.view()};
    window_launch_options launch;
    win32::u16cstring_view title{};
    if (const auto *info = coreio::server_info(initial_connect))
    {
        title = coreio::server_title(*info);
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
    assert(!title.empty());
    const auto initial_columns = static_cast<short>(width > 0 ? width : config.console.initial_cols);
    const auto initial_rows = static_cast<short>(height > 0 ? height : config.console.initial_rows);
    win32::com_apartment apartment{COINIT_APARTMENTTHREADED};
    real_window_app<coreio::win32_transport> app{
        transport, server, &initial_connect, initial_columns, initial_rows, config, launch, title, input_event};
    LOG2("window connected entry start");
    app.start();
    app.wait();
    LOG2("window connected entry done");
}

} // namespace corehost::window

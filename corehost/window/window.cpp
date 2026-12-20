#include "window.hpp"
#include "libconfig/config.hpp"

#include "libcorewindow/real_window_app.hpp"
#include "libcoreio/win32_transport.hpp"
#include "window_client_process.hpp"

#include "ntapi/condrv.hpp"

#include <Windows.h>

#include <cstddef>
#include <exception>
#include <utility>

#include "utility/env.hpp"
#include "utility/log.hpp"
#include "win32/com_apartment.hpp"

namespace corehost::window
{
void window_entry(win32::u16cstring_view title, std::u16string client_command_line,
                  win32::u16cstring_view starting_directory, const config::corehost_config &config)
{

    auto server = condrv::create_server_handle();
    win32::event server_event{win32::create_tag, true, false};
    win32::event transport_stop_event{win32::create_tag, true, false};
    coreio::win32_transport transport{server.view(), server_event.view(), transport_stop_event.view()};

    STARTUPINFOW process_startup{};
    process_startup.cb = sizeof(process_startup);
    ::GetStartupInfoW(&process_startup);

    auto columns = config.console.initial_cols;
    auto rows = config.console.initial_rows;
    if ((process_startup.dwFlags & STARTF_USECOUNTCHARS) != 0)
    {
        if (process_startup.dwXCountChars != 0)
            columns = process_startup.dwXCountChars;
        if (process_startup.dwYCountChars != 0)
            rows = process_startup.dwYCountChars;
    }
    const auto initial_columns = static_cast<short>(columns);
    const auto initial_rows = static_cast<short>(rows);
    const auto launch = window_launch_options::from_startup_info(process_startup);
    // 入口负责登记：唯一一次。
    win32::event input_event{win32::create_tag, true, false};
    coreio::set_server_info(server.view(), input_event.view());
    coreio::process_registry processes;
    win32::com_apartment apartment{COINIT_APARTMENTTHREADED};
    real_window_app<coreio::win32_transport, local_console_control, no_connect_initializer> app{
        transport, processes, server.view(),      no_connect_initializer{title}, initial_columns, initial_rows, config,
        launch,    title,     input_event.view(), local_console_control{}};
    real_window_app<coreio::win32_transport, local_console_control, no_connect_initializer>::shutdown_guard guard{app};
    app.start();
    // 启动失败时 lguard 在栈展开时发通知；成功后 release()。这里不再捕获异常：
    // 失败会一路抛到入口，由入口统一记录并退出，窗口随 app 析构而关闭。
    launch_guard lguard{client_command_line};

    window_client_process client{server.view(), title, client_command_line, starting_directory};
    lguard.release();

    LOG2("window_entry app wait");
    app.wait(client.process(), client_command_line);
    LOG2("window_entry app done");

    // 这里原本又对 client.process_id() 投递一次 CTRL_CLOSE_EVENT，是错的：
    // real_window_app 在自己的退出路径上已经用 deliver_to_all 通知了
    // processes 里的全部客户端，这一处属于重复；而且它只覆盖初始
    // shell 一个进程，shell 再启动的子进程同样连着这个控制台，却收不到事件。
    client.wait();
}

} // namespace corehost::window

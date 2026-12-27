#include "real_window_app.hpp"
#include "window_client_process.hpp"
#include "win32_transport.hpp"
#include "control_event_client.hpp"

#include "ntapi/condrv.hpp"

#include <Windows.h>
#include "win32/wait.hpp"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <thread>

int main()
{
    win32::handle server = condrv::create_server_handle();
    if (!server.valid())
    {
        std::fprintf(stderr, "server creation failed\n");
        return EXIT_FAILURE;
    }

    corehost::config::corehost_config config{};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::set_server_info(server.view(), input_event.view());
    win32::event transport_stop{win32::create_tag, true, false};
    corehost::coreio::win32_transport transport{server.view(), input_event.view(), transport_stop.view()};
    corehost::coreio::process_registry processes;
    corehost::window::real_window_app<corehost::coreio::win32_transport, corehost::window::local_console_control,
                                      corehost::window::no_connect_initializer>
        app{transport,
            processes,
            server.view(),
            corehost::window::no_connect_initializer{u"test"},
            200,
            100,
            config,
            {},
            u"test",
            input_event.view(),
            corehost::window::local_console_control{}};
    std::thread worker{[&app] { app.run(); }};
    ::Sleep(200);

    bool control_delivered = false;
    try
    {
        std::u16string command_line = u"cmd.exe /c echo hello";
        corehost::window::window_client_process client{server.view(), u"test", command_line, {}};

        const auto control_path = control_event_client_path();
        std::u16string control_command_line{u"\""};
        control_command_line += control_path;
        control_command_line += u"\"";
        corehost::window::window_client_process control_client{
            server.view(), u"test-control", control_command_line, {}};
        const auto control_wait = win32::wait_one(control_client.process(), 15000);
        if (control_wait.signaled())
        {
            DWORD exit_code = 0;
            (void)::GetExitCodeProcess(control_client.process().get(), &exit_code);
            control_delivered = exit_code == 0;
            if (!control_delivered)
            {
                std::fprintf(stderr, "window control event client exit code 0x%08lX\\n", exit_code);
            }
        }
        else
        {
            control_client.terminate();
            std::fprintf(stderr, "window control event client did not exit\\n");
        }

        const auto wait = win32::wait_one(client.process(), 5000);
        if (!wait.signaled())
        {
            std::fprintf(stderr, "client wait failed\\n");
        }
    }
    catch (const std::exception &error)
    {
        std::fprintf(stderr, "client creation failed: %s\n", error.what());
    }

    app.request_stop();
    worker.join();
    if (!control_delivered)
    {
        return EXIT_FAILURE;
    }
    std::printf("real window app client smoke passed\n");
    return EXIT_SUCCESS;
}

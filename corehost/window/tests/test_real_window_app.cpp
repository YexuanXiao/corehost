#include "real_window_app.hpp"
#include "window_client_process.hpp"
#include "win32_transport.hpp"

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

    win32::event server_event{win32::create_tag, true, false};
    win32::event transport_stop{win32::create_tag, true, false};
    corehost::coreio::win32_transport transport{server.view(), server_event.view(), transport_stop.view()};

    corehost::config::corehost_config config{};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::set_server_info(server.view(), input_event.view());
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

    try
    {
        std::u16string command_line = u"cmd.exe /c echo hello";
        corehost::window::window_client_process client{server.view(), u"test", command_line, {}};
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
    std::printf("real window app client smoke passed\n");
    return EXIT_SUCCESS;
}

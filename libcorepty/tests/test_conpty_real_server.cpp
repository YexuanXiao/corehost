#include "conpty_app.hpp"
#include "win32_transport.hpp"

#include "ntapi/condrv.hpp"
#include "win32/event.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include <Windows.h>

int main()
{
    win32::handle server = condrv::create_server_handle();
    if (!server.valid())
    {
        std::fprintf(stderr, "real ConDrv server creation failed\n");
        return EXIT_FAILURE;
    }

    HANDLE input_read = nullptr;
    HANDLE input_write = nullptr;
    HANDLE output_read = nullptr;
    HANDLE output_write = nullptr;
    HANDLE signal_read = nullptr;
    HANDLE signal_write = nullptr;
    if (::CreatePipe(&input_read, &input_write, nullptr, 0) == FALSE ||
        ::CreatePipe(&output_read, &output_write, nullptr, 0) == FALSE ||
        ::CreatePipe(&signal_read, &signal_write, nullptr, 0) == FALSE)
    {
        std::fprintf(stderr, "CreatePipe failed\n");
        return EXIT_FAILURE;
    }

    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::set_server_info(server.view(), input_event.view());
    win32::event transport_stop{win32::create_tag, true, false};
    corehost::coreio::win32_transport transport{server.view(), input_event.view(), transport_stop.view()};
    corehost::coreio::process_registry processes;
    corehost::conpty::conpty_app<corehost::coreio::win32_transport, corehost::coreio::server_connection> app{
        transport,
        processes,
        corehost::coreio::server_connection{server.view()},
        win32::handle_view{input_read},
        win32::handle_view{output_write},
        win32::handle_view{signal_read},
        input_event.view(),
        corehost::interop::cell_extent{20, 2},
        corehost::config::text_measurement::graphemes,
        true,
        false};
    std::thread worker{[&app] { app.run(); }};
    app.request_stop();
    worker.join();

    ::CloseHandle(output_write);
    output_write = nullptr;
    std::string output;
    char buffer[512];
    DWORD read = 0;
    while (::ReadFile(output_read, buffer, sizeof(buffer), &read, nullptr) != FALSE && read != 0)
    {
        output.append(buffer, read);
    }
    const auto focus_enabled = output.find("\x1b[?1004h");
    const auto win32_enabled = output.find("\x1b[?9001h");
    const auto focus_disabled = output.find("\x1b[?1004l");
    const auto win32_disabled = output.find("\x1b[?9001l");
    if (focus_enabled == std::string::npos || win32_enabled == std::string::npos ||
        focus_disabled == std::string::npos || win32_disabled == std::string::npos || focus_disabled < focus_enabled ||
        win32_disabled < win32_enabled)
    {
        std::fprintf(stderr, "conpty teardown mode order failed: %s\n", output.c_str());
        ::CloseHandle(input_read);
        ::CloseHandle(input_write);
        ::CloseHandle(output_read);
        ::CloseHandle(signal_read);
        ::CloseHandle(signal_write);
        return EXIT_FAILURE;
    }

    ::CloseHandle(input_read);
    ::CloseHandle(input_write);
    ::CloseHandle(output_read);
    ::CloseHandle(signal_read);
    ::CloseHandle(signal_write);
    std::printf("conpty real server smoke passed\n");
    return EXIT_SUCCESS;
}

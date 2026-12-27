#include "console_connection_ingress.hpp"
#include "testing/console_kernel.hpp"
#include "win32/event.hpp"

#include <cstdio>
#include <cstdlib>

#include <Windows.h>

int main()
{
    HANDLE input_read = nullptr;
    HANDLE input_write = nullptr;
    HANDLE output_read = nullptr;
    HANDLE output_write = nullptr;
    if (::CreatePipe(&input_read, &input_write, nullptr, 0) == FALSE ||
        ::CreatePipe(&output_read, &output_write, nullptr, 0) == FALSE)
    {
        std::fprintf(stderr, "CreatePipe failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    win32::handle server = condrv::create_server_handle();
    win32::event server_event{win32::create_tag, true, false};
    if (server.valid())
    {
        corehost::coreio::set_server_info(server.view(), server_event.view());
    }
    if (!server.valid())
    {
        std::fprintf(stderr, "real ConDrv server creation failed\n");
        return EXIT_FAILURE;
    }
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{8, 2}, processes, objects, window, payload, input_event.view()};
    corehost::consolehost::console_connection_ingress<corehost::coreio::server_connection> ingress{
        server.view(), kernel.processes(), objects};

    corehost::coreio::io_msg connect{};
    connect.descriptor.Function = CONSOLE_IO_CONNECT;
    connect.descriptor.Process = 123;
    connect.descriptor.InputSize = 0;
    if (!ingress.handle(connect) || !ingress.connected() || connect.complete.IoStatus.Status != 0 ||
        connect.complete.IoStatus.Information != sizeof(CD_CONNECTION_INFORMATION))
    {
        std::fprintf(stderr, "connect ingress failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg disconnect{};
    disconnect.descriptor.Function = CONSOLE_IO_DISCONNECT;
    disconnect.descriptor.Process = 123;
    if (!ingress.handle(disconnect) || disconnect.complete.IoStatus.Status != 0)
    {
        std::fprintf(stderr, "disconnect ingress failed\n");
        return EXIT_FAILURE;
    }

    ::CloseHandle(input_read);
    ::CloseHandle(input_write);
    ::CloseHandle(output_read);
    ::CloseHandle(output_write);
    std::printf("console connection ingress test passed\n");
    return EXIT_SUCCESS;
}

#include "console_connection_ingress.hpp"
#include "testing/console_kernel.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"
#include "console_server_ingress.hpp"

#include "win32/wait.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{20, 2}, processes, objects, window, payload, input_event.view()};
    kernel.state().input_mode &= ~corehost::interop::win32::enable_line_input;
    corehost::console::host_console_kernel_ingress kernel_ingress{kernel.context(), kernel.api()};
    corehost::consolehost::console_connection_ingress<corehost::coreio::server_connection> connection{
        win32::handle_view{}, kernel.processes(), objects};
    corehost::consolehost::console_raw_ingress raw{kernel.context()};
    corehost::consolehost::console_server_ingress<corehost::coreio::server_connection,
                                                  corehost::console::host_console_surface>
        server{connection, kernel_ingress, raw, win32::handle_view{}};

    corehost::coreio::io_msg read{};
    read.descriptor.Function = CONSOLE_IO_RAW_READ;
    read.descriptor.OutputSize = sizeof(read.body);
    if (server.handle(read))
    {
        std::fprintf(stderr, "server raw suspend failed\n");
        return EXIT_FAILURE;
    }

    kernel_ingress.feed_input(u"K");
    if (!server.complete_pending(read) || read.complete.IoStatus.Status != 0 ||
        read.complete.IoStatus.Information != 1 || read.body[0] != 'K')
    {
        std::fprintf(stderr, "server raw complete failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg api{};
    api.descriptor.Function = CONSOLE_IO_USER_DEFINED;
    api.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SCREENBUFFERINFO_MSG);
    api.descriptor.OutputSize = sizeof(api.body);
    auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(api.body);
    header->ApiNumber = ConsolepGetScreenBufferInfo;
    if (!server.handle(api) || api.complete.IoStatus.Status != 0)
    {
        std::fprintf(stderr, "server api route failed\n");
        return EXIT_FAILURE;
    }

    kernel_ingress.clear();
    corehost::coreio::io_msg raw_write{};
    raw_write.descriptor.Function = CONSOLE_IO_RAW_WRITE;
    raw_write.descriptor.InputSize = 2;
    raw_write.body[0] = 'W';
    raw_write.body[1] = 'X';
    if (!server.handle(raw_write) || raw_write.complete.IoStatus.Status != 0 ||
        raw_write.complete.IoStatus.Information != 2 || kernel.screen().at(0, 0).primary() != u'W' ||
        kernel.screen().at(1, 0).primary() != u'X')
    {
        std::fprintf(stderr, "server raw write failed\n");
        return EXIT_FAILURE;
    }

    const std::uintptr_t input_id = 0x1234;
    const std::uintptr_t input_ids[]{input_id};
    objects.input_object = input_id;
    objects.input_objects = input_ids;
    kernel_ingress.feed_input(u"KEEP");
    if (kernel.input().empty() || !win32::wait_one(input_event.view(), 0).signaled())
    {
        std::fprintf(stderr, "server input setup for raw flush failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg raw_flush{};
    raw_flush.descriptor.Function = CONSOLE_IO_RAW_FLUSH;
    raw_flush.descriptor.Object = 99;
    if (!server.handle(raw_flush) ||
        raw_flush.complete.IoStatus.Status != corehost::coreio::error::status_invalid_handle ||
        kernel.input().empty() || !win32::wait_one(input_event.view(), 0).signaled())
    {
        std::fprintf(stderr, "server raw flush invalid object failed\n");
        return EXIT_FAILURE;
    }

    raw_flush = {};
    raw_flush.descriptor.Function = CONSOLE_IO_RAW_FLUSH;
    raw_flush.descriptor.Object = input_id;
    if (!server.handle(raw_flush) || raw_flush.complete.IoStatus.Status != 0 || !kernel.input().empty() ||
        win32::wait_one(input_event.view(), 0).signaled() || raw_flush.complete.IoStatus.Information != 0 ||
        raw_flush.complete.Write.Size != 0)
    {
        std::fprintf(stderr, "server raw flush failed\n");
        return EXIT_FAILURE;
    }

    std::printf("console server ingress test passed\n");
    return EXIT_SUCCESS;
}

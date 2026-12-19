#include "testing/console_kernel.hpp"
#include "console_kernel_ingress.hpp"

#include "condrv_io.hpp"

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
    corehost::console::host_console_kernel_ingress ingress{kernel.context(), kernel.api()};

    ingress.feed_input(u"a");
    if (kernel.input().record_count() == 0)
    {
        std::fprintf(stderr, "input was not queued\n");
        return EXIT_FAILURE;
    }

    ingress.apply_resize(10, 3);
    if (kernel.screen().width() != 10 || kernel.screen().height() != 3 || kernel.screen().width() != 10 ||
        kernel.screen().height() != 3)
    {
        std::fprintf(stderr, "resize ingress failed\n");
        return EXIT_FAILURE;
    }

    ingress.clear();
    const char raw[] = "XY";
    ingress.write_raw(std::span<const char>{raw, 2});
    if (kernel.screen().at(0, 0).primary() != u'X' || kernel.screen().at(1, 0).primary() != u'Y')
    {
        std::fprintf(stderr, "raw write ingress failed\n");
        return EXIT_FAILURE;
    }

    ingress.clear();
    const char vt52[] = "\x1b[2;2H\x1b[?2l\x1b"
                        "A";
    ingress.write_raw(std::span<const char>{vt52, sizeof(vt52) - 1});
    if (kernel.state().private_mode_enabled(corehost::console::private_mode::ansi) || kernel.screen().cursor_x() != 1 ||
        kernel.screen().cursor_y() != 0)
    {
        std::fprintf(stderr, "raw VT52 output parser switch failed\n");
        return EXIT_FAILURE;
    }
    const char vt52_exit[] = "\x1b<";
    ingress.write_raw(std::span<const char>{vt52_exit, sizeof(vt52_exit) - 1});
    if (!kernel.state().private_mode_enabled(corehost::console::private_mode::ansi))
    {
        std::fprintf(stderr, "raw VT52 exit failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg message{};
    message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SCREENBUFFERINFO_MSG);
    message.descriptor.OutputSize = sizeof(message.body);
    auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
    header->ApiNumber = ConsolepGetScreenBufferInfo;
    if (!ingress.handle_api(message) || message.complete.IoStatus.Status != 0 ||
        message.complete.IoStatus.Information != sizeof(CONSOLE_SCREENBUFFERINFO_MSG))
    {
        std::fprintf(stderr, "api ingress failed\n");
        return EXIT_FAILURE;
    }

    ingress.clear();
    if (kernel.screen().cursor_x() != 0 || kernel.screen().cursor_y() != 0)
    {
        std::fprintf(stderr, "clear ingress failed\n");
        return EXIT_FAILURE;
    }

    std::printf("console kernel ingress test passed\n");
    return EXIT_SUCCESS;
}

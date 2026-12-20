#include "testing/console_kernel.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"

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
        corehost::interop::cell_extent{80, 25}, processes, objects, window, payload, input_event.view()};
    kernel.state().input_mode &= ~corehost::interop::win32::enable_line_input;
    corehost::console::host_console_kernel_ingress input_ingress{kernel.context(), kernel.api()};
    corehost::conpty::console_raw_ingress raw_ingress{kernel.context()};

    char empty[1]{};
    if (raw_ingress.read(std::span<char>{empty, 1}) != 0 || !raw_ingress.read_pending())
    {
        std::fprintf(stderr, "raw pending state failed\n");
        return EXIT_FAILURE;
    }

    input_ingress.feed_input(u"AB");
    char output[8]{};
    const auto count = raw_ingress.read(std::span<char>{output, sizeof(output)});
    if (count != 2 || output[0] != 'A' || output[1] != 'B' || raw_ingress.read_pending())
    {
        std::fprintf(stderr, "raw text read failed\n");
        return EXIT_FAILURE;
    }

    kernel.state().input_code_page = CP_UTF8;
    input_ingress.feed_input(u"\U0001F600");
    const auto utf8_count = raw_ingress.read(std::span<char>{output, sizeof(output)});
    if (utf8_count != 4 || static_cast<unsigned char>(output[0]) != 0xF0 ||
        static_cast<unsigned char>(output[1]) != 0x9F || static_cast<unsigned char>(output[2]) != 0x98 ||
        static_cast<unsigned char>(output[3]) != 0x80)
    {
        std::fprintf(stderr, "raw utf8 encoding failed\n");
        return EXIT_FAILURE;
    }

    kernel.state().input_code_page = 1252;
    input_ingress.feed_input(u"\u00E9");
    const auto cp_count = raw_ingress.read(std::span<char>{output, sizeof(output)});
    if (cp_count != 1 || static_cast<unsigned char>(output[0]) != 0xE9)
    {
        std::fprintf(stderr, "raw code-page encoding failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg raw_message{};
    raw_message.descriptor.OutputSize = sizeof(raw_message.body);
    if (raw_ingress.handle_raw_read(raw_message) || !raw_ingress.read_pending())
    {
        std::fprintf(stderr, "raw suspend failed\n");
        return EXIT_FAILURE;
    }
    input_ingress.feed_input(u"Z");
    if (!raw_ingress.complete_pending() || raw_message.complete.IoStatus.Status != 0 ||
        raw_message.complete.IoStatus.Information != 1 || raw_message.body[0] != 'Z')
    {
        std::fprintf(stderr, "raw complete failed\n");
        return EXIT_FAILURE;
    }

    kernel.state().input_mode |=
        (corehost::interop::win32::enable_line_input | corehost::interop::win32::enable_echo_input);
    input_ingress.feed_input(u"AB\r");
    char cooked[8]{};
    const auto cooked_count = raw_ingress.read(std::span<char>{cooked, sizeof(cooked)});
    if (cooked_count != 4 || cooked[0] != 'A' || cooked[1] != 'B' || cooked[2] != '\r' || cooked[3] != '\n')
    {
        std::fprintf(stderr, "cooked line read failed\n");
        return EXIT_FAILURE;
    }
    if (kernel.screen().at(0, 0).primary() != u'A' || kernel.screen().at(1, 0).primary() != u'B')
    {
        std::fprintf(stderr, "cooked echo failed\n");
        return EXIT_FAILURE;
    }

    input_ingress.feed_input(u"AB");
    input_ingress.feed_input(u"\x1b[D");
    input_ingress.feed_input(u"X\r");
    const auto edited_count = raw_ingress.read(std::span<char>{cooked, sizeof(cooked)});
    if (edited_count != 5 || cooked[0] != 'A' || cooked[1] != 'X' || cooked[2] != 'B' || cooked[3] != '\r' ||
        cooked[4] != '\n')
    {
        std::fprintf(stderr, "cooked cursor edit failed\n");
        return EXIT_FAILURE;
    }

    input_ingress.feed_input(u"\x03");
    if (raw_ingress.read(std::span<char>{cooked, sizeof(cooked)}) != 0 || !raw_ingress.take_alerted())
    {
        std::fprintf(stderr, "cooked alert failed\n");
        return EXIT_FAILURE;
    }

    raw_ingress.on_input_eof();
    if (!raw_ingress.eof())
    {
        std::fprintf(stderr, "raw eof state failed\n");
        return EXIT_FAILURE;
    }

    std::printf("console raw ingress test passed\n");
    return EXIT_SUCCESS;
}

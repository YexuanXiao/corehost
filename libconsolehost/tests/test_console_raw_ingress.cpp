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
    corehost::consolehost::console_raw_ingress raw_ingress{kernel.context()};

    char empty[1]{};
    if (raw_ingress.read(std::span<char>{empty, 1}) != 0)
    {
        std::fprintf(stderr, "empty raw read failed\n");
        return EXIT_FAILURE;
    }

    input_ingress.feed_input(u"AB");
    char output[8]{};
    const auto count = raw_ingress.read(std::span<char>{output, sizeof(output)});
    if (count != 2 || output[0] != 'A' || output[1] != 'B')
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
    if (raw_ingress.handle_raw_read(raw_message))
    {
        std::fprintf(stderr, "raw suspend failed\n");
        return EXIT_FAILURE;
    }
    input_ingress.feed_input(u"Z");
    if (!raw_ingress.complete_pending(raw_message) || raw_message.complete.IoStatus.Status != 0 ||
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

    // processed input 开启时 ETX 由统一控制键入口消费；关闭时它才会作为
    // 普通输入进入 raw 行编辑器，并走 raw 行内的 alerted 路径。
    kernel.state().input_mode &= ~corehost::interop::win32::enable_processed_input;
    input_ingress.feed_input(u"\x03");
    if (raw_ingress.read(std::span<char>{cooked, sizeof(cooked)}) != 0 || !raw_ingress.take_alerted())
    {
        std::fprintf(stderr, "cooked alert failed\n");
        return EXIT_FAILURE;
    }
    kernel.state().input_mode |= corehost::interop::win32::enable_processed_input;

    // 行输入 RAW_READ 被 Ctrl+Break 终止后，未提交的部分行必须丢弃；
    // 已经完成的行缓冲 raw_ 不属于这次取消，下一次读取应从新输入开始。
    input_ingress.feed_input(u"A");
    corehost::coreio::io_msg cancelled_line{};
    cancelled_line.descriptor.OutputSize = sizeof(cancelled_line.body);
    if (raw_ingress.handle_raw_read(cancelled_line))
    {
        std::fprintf(stderr, "partial line RAW_READ did not suspend\n");
        return EXIT_FAILURE;
    }
    raw_ingress.terminate_pending(cancelled_line, corehost::coreio::error::status_alerted);
    input_ingress.feed_input(u"B\r");
    const auto resumed_count = raw_ingress.read(std::span<char>{cooked, sizeof(cooked)});
    if (cancelled_line.complete.IoStatus.Status != corehost::coreio::error::status_alerted || resumed_count != 3 ||
        cooked[0] != 'B' || cooked[1] != '\r' || cooked[2] != '\n')
    {
        std::fprintf(stderr, "cancelled RAW_READ line leaked into the next read\n");
        return EXIT_FAILURE;
    }

    // 另一个 raw 请求被终止时，不能清掉仍由原请求持有的部分行。
    kernel.state().input_mode = corehost::interop::win32::enable_line_input;
    corehost::coreio::io_msg owner_line{};
    owner_line.descriptor.Process = 42;
    owner_line.descriptor.Identifier = LUID{1, 0};
    owner_line.descriptor.OutputSize = sizeof(owner_line.body);
    corehost::coreio::io_msg other_line{};
    other_line.descriptor.Process = 43;
    other_line.descriptor.Identifier = LUID{2, 0};
    other_line.descriptor.OutputSize = sizeof(other_line.body);

    input_ingress.feed_input(u"X");
    if (raw_ingress.handle_raw_read(owner_line))
    {
        std::fprintf(stderr, "owned line RAW_READ did not suspend\n");
        return EXIT_FAILURE;
    }
    if (raw_ingress.handle_raw_read(other_line))
    {
        std::fprintf(stderr, "second line RAW_READ did not defer\n");
        return EXIT_FAILURE;
    }
    raw_ingress.terminate_pending(other_line, corehost::coreio::error::status_alerted);
    input_ingress.feed_input(u"Y\r");
    if (!raw_ingress.complete_pending(owner_line) ||
        owner_line.complete.IoStatus.Status != 0 || owner_line.complete.IoStatus.Information != 4 ||
        owner_line.body[0] != 'X' || owner_line.body[1] != 'Y' || owner_line.body[2] != '\r' ||
        owner_line.body[3] != '\n')
    {
        std::fprintf(stderr, "other RAW_READ termination discarded the owner's partial line\n");
        return EXIT_FAILURE;
    }

    std::printf("console raw ingress test passed\n");
    return EXIT_SUCCESS;
}

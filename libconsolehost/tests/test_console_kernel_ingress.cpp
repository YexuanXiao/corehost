#include "testing/console_kernel.hpp"
#include "console_kernel_ingress.hpp"

#include "condrv_io.hpp"
#include "win32/srwlock.hpp"

#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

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
    processes.add(42, 7);

    ingress.feed_input(u"a");
    if (kernel.input().record_count() == 0)
    {
        std::fprintf(stderr, "input was not queued\n");
        return EXIT_FAILURE;
    }

    kernel.input().clear();
    kernel.state().input_mode |= corehost::interop::win32::enable_window_input;
    ingress.apply_resize(10, 3);
    if (kernel.screen().width() != 10 || kernel.screen().height() != 3 || kernel.screen().width() != 10 ||
        kernel.screen().height() != 3)
    {
        std::fprintf(stderr, "resize ingress failed\n");
        return EXIT_FAILURE;
    }
    corehost::consoleinput::input_event resize_event{};
    if (kernel.input().read(std::span{&resize_event, 1}) != 1 ||
        !resize_event.is(corehost::consoleinput::input_event_type::window) ||
        resize_event.window().size != corehost::interop::cell_extent{10, 3})
    {
        std::fprintf(stderr, "resize ingress window event mismatch\n");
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
    kernel.screen().set_cursor_position(2, 1);
    (void)kernel.screen().write_text_lines(u"KEEP", kernel.state().measurement, kernel.state().ambiguous_is_wide,
                                           kernel.state().default_style, false, 0, 2, true);
    kernel.screen().set_cursor_position(2, 1);
    ingress.clear(true);
    if (kernel.screen().cursor_x() != 2 || kernel.screen().cursor_y() != 0 ||
        kernel.screen().at(2, 0).primary() != u'K' || kernel.screen().at(5, 0).primary() != u'P' ||
        !kernel.screen().at(0, 1).is_blank())
    {
        std::fprintf(stderr, "keep-cursor clear ingress failed\n");
        return EXIT_FAILURE;
    }
    ingress.clear();
    if (kernel.screen().cursor_x() != 0 || kernel.screen().cursor_y() != 0)
    {
        std::fprintf(stderr, "clear ingress failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg ctrl_message{};
    ctrl_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_CTRLEVENT_MSG);
    ctrl_message.descriptor.OutputSize = sizeof(ctrl_message.body);
    auto *ctrl_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(ctrl_message.body);
    ctrl_header->ApiNumber = ConsolepGenerateCtrlEvent;
    auto *ctrl_request = reinterpret_cast<CONSOLE_CTRLEVENT_MSG *>(ctrl_message.body + sizeof(CONSOLE_MSG_HEADER));
    ctrl_request->CtrlEvent = CTRL_BREAK_EVENT;
    ctrl_request->ProcessGroupId = 7;
    {
        std::unique_lock<win32::srwlock> ctrl_lock{kernel.shared_state().lock()};
        if (!ingress.handle_api(ctrl_message) || ctrl_message.complete.IoStatus.Status != 0)
        {
            std::fprintf(stderr, "ctrl event API failed\n");
            return EXIT_FAILURE;
        }
        const auto ctrl_events = kernel.api().collect_ctrl_events();
        if (ctrl_events.size() != 1 || ctrl_events[0].first != CTRL_BREAK_EVENT || ctrl_events[0].second != 42)
        {
            std::fprintf(stderr, "ctrl event delivery failed\n");
            return EXIT_FAILURE;
        }
    }

    {
        std::unique_lock<win32::srwlock> ctrl_lock{kernel.shared_state().lock()};
        ingress.feed_input(u"\x1b[67;46;3;1;8;1_"); // Win32 Ctrl+C key-down
        const auto termination = kernel.api().take_input_termination();
        if (termination != corehost::consoleapi::read_termination::ctrl_c)
        {
            std::fprintf(stderr, "input control termination was not recorded\n");
            return EXIT_FAILURE;
        }
        const auto input_ctrl_events = kernel.api().collect_ctrl_events();
        if (input_ctrl_events.size() != 1 || input_ctrl_events[0].first != CTRL_C_EVENT ||
            input_ctrl_events[0].second != 42)
        {
            std::fprintf(stderr, "input control event delivery failed\n");
            return EXIT_FAILURE;
        }
    }

    {
        std::unique_lock<win32::srwlock> ctrl_lock{kernel.shared_state().lock()};
        kernel.input().clear();
        ingress.feed_input(u"\x03");
        if (kernel.api().take_input_termination() != corehost::consoleapi::read_termination::ctrl_c ||
            !kernel.input().empty())
        {
            std::fprintf(stderr, "raw ETX did not become a consumed ctrl+c\n");
            return EXIT_FAILURE;
        }
        const auto raw_ctrl_events = kernel.api().collect_ctrl_events();
        if (raw_ctrl_events.size() != 1 || raw_ctrl_events[0].first != CTRL_C_EVENT ||
            raw_ctrl_events[0].second != 42)
        {
            std::fprintf(stderr, "raw ETX control event delivery failed\n");
            return EXIT_FAILURE;
        }

        kernel.state().input_mode &= ~corehost::interop::win32::enable_processed_input;
        kernel.input().clear();
        ingress.feed_input(u"\x03");
        if (kernel.api().take_input_termination() != corehost::consoleapi::read_termination::none ||
            kernel.input().empty())
        {
            std::fprintf(stderr, "raw ETX was not queued when processed input is disabled\n");
            return EXIT_FAILURE;
        }
    }

    std::printf("console kernel ingress test passed\n");
    return EXIT_SUCCESS;
}

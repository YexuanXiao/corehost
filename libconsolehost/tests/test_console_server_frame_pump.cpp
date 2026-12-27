#include "console_connection_ingress.hpp"
#include "testing/console_kernel.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"
#include "console_server_frame_pump.hpp"
#include "console_server_ingress.hpp"

#include "win32/event.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <vector>

#include <Windows.h>

namespace
{
corehost::coreio::io_msg last_completed{};

void capture_completion(win32::handle_view, corehost::coreio::io_msg &message) noexcept
{
    last_completed = message;
}

corehost::coreio::io_msg make_read_console_message(std::uintptr_t process, std::uint64_t identifier,
                                                   std::size_t capacity_units)
{
    corehost::coreio::io_msg message{};
    message.descriptor.Function = CONSOLE_IO_USER_DEFINED;
    message.descriptor.Process = process;
    message.descriptor.Identifier = LUID{static_cast<DWORD>(identifier), 0};
    message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + capacity_units * sizeof(char16_t);
    auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
    header->ApiNumber = ConsolepReadConsole;
    auto *request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
    request->Unicode = TRUE;
    return message;
}
} // namespace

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
    corehost::consolehost::console_server_frame_pump<corehost::coreio::server_connection,
                                                     corehost::console::host_console_surface>
        pump{server, corehost::consolehost::frame_completion_sink{win32::handle_view{}, &capture_completion}};

    corehost::coreio::io_msg message{};
    message.descriptor.Function = CONSOLE_IO_RAW_READ;
    message.descriptor.OutputSize = sizeof(message.body);

    (void)pump.handle(message);
    if (!pump.pending())
    {
        std::fprintf(stderr, "raw frame was not suspended\n");
        return EXIT_FAILURE;
    }

    kernel_ingress.feed_input(u"P");
    pump.complete_pending();
    if (pump.pending() || last_completed.complete.IoStatus.Status != 0 ||
        last_completed.complete.IoStatus.Information != 1 || last_completed.body[0] != 'P')
    {
        std::fprintf(stderr, "frame pending completion failed\n");
        return EXIT_FAILURE;
    }

    pump.complete_pending();
    if (pump.pending())
    {
        std::fprintf(stderr, "frame pending completed twice\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg console_message{};
    console_message.descriptor.Function = CONSOLE_IO_USER_DEFINED;
    console_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    console_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 3 * sizeof(char16_t);
    auto *console_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(console_message.body);
    console_header->ApiNumber = ConsolepReadConsole;
    auto *console_request =
        reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(console_message.body + sizeof(CONSOLE_MSG_HEADER));
    console_request->Unicode = TRUE;

    (void)pump.handle(console_message);
    if (!pump.pending())
    {
        std::fprintf(stderr, "console read frame was not suspended\n");
        return EXIT_FAILURE;
    }

    kernel.input().push(corehost::consoleinput::input_event{
        corehost::consoleinput::key_event{u'\r'},
    });
    pump.complete_pending();
    const auto *completed_request =
        reinterpret_cast<const CONSOLE_READCONSOLE_MSG *>(last_completed.body + sizeof(CONSOLE_MSG_HEADER));
    if (pump.pending() || last_completed.complete.IoStatus.Status != 0 ||
        completed_request->NumBytes != sizeof(char16_t) ||
        *reinterpret_cast<const char16_t *>(last_completed.body + sizeof(CONSOLE_MSG_HEADER) +
                                            sizeof(CONSOLE_READCONSOLE_MSG)) != u'\r')
    {
        std::fprintf(stderr, "console pending read completion failed: status=%08x bytes=%u body=%04x pending=%d\n",
                     static_cast<unsigned>(last_completed.complete.IoStatus.Status),
                     static_cast<unsigned>(completed_request->NumBytes), static_cast<unsigned>(last_completed.body[0]),
                     pump.pending() ? 1 : 0);
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg cancel_message{};
    cancel_message.descriptor.Function = CONSOLE_IO_USER_DEFINED;
    cancel_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    cancel_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + sizeof(char16_t);
    auto *cancel_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(cancel_message.body);
    cancel_header->ApiNumber = ConsolepReadConsole;
    auto *cancel_request =
        reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(cancel_message.body + sizeof(CONSOLE_MSG_HEADER));
    cancel_request->Unicode = TRUE;
    (void)pump.handle(cancel_message);
    pump.terminate_input(corehost::consoleapi::read_termination::ctrl_break);
    if (pump.pending() || last_completed.complete.IoStatus.Status != corehost::coreio::error::status_alerted)
    {
        std::fprintf(stderr, "console pending cancel failed\n");
        return EXIT_FAILURE;
    }

    // The VT input stream ending is mapped to the normal input
    // handle-closing path; pending reads must not look like successful empty
    // reads.
    {
        corehost::coreio::io_msg closing_message{};
        closing_message.descriptor.Function = CONSOLE_IO_RAW_READ;
        closing_message.descriptor.OutputSize = sizeof(closing_message.body);
        (void)pump.handle(closing_message);
        if (!pump.pending())
        {
            std::fprintf(stderr, "closing read was not suspended\n");
            return EXIT_FAILURE;
        }
        pump.terminate_input(corehost::consoleapi::read_termination::handle_closing);
        if (pump.pending() || last_completed.complete.IoStatus.Status != corehost::coreio::error::status_alerted)
        {
            std::fprintf(stderr, "input closing did not complete pending read with alerted\n");
            return EXIT_FAILURE;
        }
    }

    // Closing one input handle notifies readers waiting on the shared input
    // object, not only readers whose descriptor names that exact handle.
    std::vector<std::uintptr_t> input_ids{0x20, 0x30};
    objects.input_object = 0x20;
    objects.input_objects = input_ids;
    {
        auto make_read = [](std::uintptr_t object) {
            corehost::coreio::io_msg message{};
            message.descriptor.Function = CONSOLE_IO_USER_DEFINED;
            message.descriptor.Object = object;
            message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
            message.descriptor.OutputSize = sizeof(CONSOLE_READCONSOLE_MSG) + sizeof(char16_t);
            auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
            header->ApiNumber = ConsolepReadConsole;
            auto *request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
            request->Unicode = TRUE;
            return message;
        };
        auto first = make_read(0x20);
        auto second = make_read(0x30);
        (void)pump.handle(first);
        (void)pump.handle(second);
        if (!pump.pending())
        {
            std::fprintf(stderr, "input close test did not suspend reads\n");
            return EXIT_FAILURE;
        }
        corehost::coreio::io_msg close{};
        close.descriptor.Function = CONSOLE_IO_CLOSE_OBJECT;
        close.descriptor.Object = 0x20;
        (void)pump.handle(close);
        if (pump.pending() || last_completed.complete.IoStatus.Status != corehost::coreio::error::status_alerted)
        {
            std::fprintf(stderr, "input handle close did not notify shared input waiters\n");
            return EXIT_FAILURE;
        }
    }

    // 回归：ConDrv 读线程的处理序列。
    //
    // 每次处理一帧后，若输入缓冲非空就补完挂起帧；漏掉这一步的话，
    // 挂起的 RAW_READ 永远不会完成，下一条 READ_IO 也就发不出去。
    {
        corehost::coreio::io_msg drain_message{};
        drain_message.descriptor.Function = CONSOLE_IO_RAW_READ;
        drain_message.descriptor.OutputSize = sizeof(drain_message.body);

        // 1) 处理帧：输入缓冲为空，RAW_READ 挂起。
        (void)pump.handle(drain_message);
        if (!pump.pending())
        {
            std::fprintf(stderr, "drain regression: raw frame was not suspended\n");
            return EXIT_FAILURE;
        }

        // 2) 之后又有输入到达（新的帧把它带进来）。
        kernel.input().push(corehost::consoleinput::input_event{corehost::utility::raw_u16string{u"Z"}});

        // 3) 收尾：输入非空就完成挂起帧。
        if (kernel.input().empty())
        {
            std::fprintf(stderr, "drain regression: input should be readable\n");
            return EXIT_FAILURE;
        }
        pump.complete_pending();
        if (pump.pending())
        {
            std::fprintf(stderr, "drain regression: pending frame was not completed after draining\n");
            return EXIT_FAILURE;
        }
        if (last_completed.complete.IoStatus.Status != 0 || last_completed.complete.IoStatus.Information == 0)
        {
            std::fprintf(stderr, "drain regression: bad completion status=%08x info=%llu\n",
                         static_cast<unsigned>(last_completed.complete.IoStatus.Status),
                         static_cast<unsigned long long>(last_completed.complete.IoStatus.Information));
            return EXIT_FAILURE;
        }
    }

    // 阻塞的 ReadConsoleInputW 不能阻塞后续 WriteConsoleW：挂起输入帧时，
    // 新的输出帧仍必须在同一个 frame pump 中立即完成。
    {
        kernel.input().clear();
        objects.input_object = 0x30;
        objects.input_objects = input_ids;
        corehost::coreio::io_msg input_wait{};
        input_wait.descriptor.Function = CONSOLE_IO_USER_DEFINED;
        input_wait.descriptor.Object = 0x30;
        input_wait.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEINPUT_MSG);
        input_wait.descriptor.OutputSize =
            sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEINPUT_MSG) + sizeof(INPUT_RECORD);
        auto *input_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(input_wait.body);
        input_header->ApiNumber = ConsolepGetConsoleInput;
        auto *input_request =
            reinterpret_cast<CONSOLE_GETCONSOLEINPUT_MSG *>(input_wait.body + sizeof(CONSOLE_MSG_HEADER));
        input_request->Flags = 0;
        input_request->Unicode = TRUE;

        if (pump.handle(input_wait) != corehost::coreio::request_state::pending || !pump.pending())
        {
            std::fprintf(stderr, "blocking input frame was not suspended status=%08x\n",
                         static_cast<unsigned>(input_wait.complete.IoStatus.Status));
            return EXIT_FAILURE;
        }

        constexpr std::u16string_view output_text{u"Hello\r\n"};
        corehost::coreio::io_msg write{};
        write.descriptor.Function = CONSOLE_IO_USER_DEFINED;
        write.descriptor.InputSize =
            sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLE_MSG) + output_text.size() * sizeof(char16_t);
        write.descriptor.OutputSize = sizeof(write.body);
        auto *write_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(write.body);
        write_header->ApiNumber = ConsolepWriteConsole;
        auto *write_request = reinterpret_cast<CONSOLE_WRITECONSOLE_MSG *>(write.body + sizeof(CONSOLE_MSG_HEADER));
        write_request->Unicode = TRUE;
        std::memcpy(write.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLE_MSG), output_text.data(),
                    output_text.size() * sizeof(char16_t));

        if (pump.handle(write) != corehost::coreio::request_state::completed)
        {
            std::fprintf(stderr, "WriteConsoleW did not complete while ReadConsoleInputW was pending\n");
            return EXIT_FAILURE;
        }
        if (!pump.pending())
        {
            std::fprintf(stderr, "WriteConsoleW consumed the pending input request\n");
            return EXIT_FAILURE;
        }
        if (write.complete.IoStatus.Status != 0)
        {
            std::fprintf(stderr, "WriteConsoleW failed while input was pending: %08x\n",
                         static_cast<unsigned>(write.complete.IoStatus.Status));
            return EXIT_FAILURE;
        }
        constexpr std::u16string_view expected_screen{u"Hello"};
        for (std::size_t i = 0; i < expected_screen.size(); ++i)
        {
            if (kernel.screen().at(i, 0).primary() != expected_screen[i])
            {
                std::fprintf(stderr, "WriteConsoleW did not reach the screen\n");
                return EXIT_FAILURE;
            }
        }
    }

    // RAW_FLUSH clears the input record queue but must leave a suspended input
    // read pending. It must not terminate or consume the waiting request.
    {
        corehost::coreio::io_msg raw_flush{};
        raw_flush.descriptor.Function = CONSOLE_IO_RAW_FLUSH;
        raw_flush.descriptor.Object = 0x30;
        if (pump.handle(raw_flush) != corehost::coreio::request_state::completed ||
            raw_flush.complete.IoStatus.Status != 0 || !pump.pending())
        {
            std::fprintf(stderr, "RAW_FLUSH terminated a pending input read\n");
            return EXIT_FAILURE;
        }

        kernel_ingress.feed_input(u"Q");
        pump.complete_pending();
        if (pump.pending() || last_completed.complete.IoStatus.Status != 0)
        {
            std::fprintf(stderr, "RAW_FLUSH left the pending input read unusable\n");
            return EXIT_FAILURE;
        }
    }

    // 原始 VT ETX 必须终止挂起的 cooked ReadConsole，而不是作为普通字符
    // 进入输入队列并让读请求继续挂起。
    {
        kernel.state().input_mode =
            corehost::interop::win32::enable_line_input | corehost::interop::win32::enable_processed_input;
        kernel.input().clear();
        corehost::coreio::io_msg cooked{};
        cooked.descriptor.Function = CONSOLE_IO_USER_DEFINED;
        cooked.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
        cooked.descriptor.OutputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + sizeof(char16_t);
        auto *cooked_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(cooked.body);
        cooked_header->ApiNumber = ConsolepReadConsole;
        auto *cooked_request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(cooked.body + sizeof(CONSOLE_MSG_HEADER));
        cooked_request->Unicode = TRUE;
        if (pump.handle(cooked) != corehost::coreio::request_state::pending || !pump.pending())
        {
            std::fprintf(stderr, "raw ETX cooked read did not suspend\n");
            return EXIT_FAILURE;
        }
        kernel_ingress.feed_input(u"\x03");
        const auto reason = kernel.api().take_input_termination();
        if (reason != corehost::consoleapi::read_termination::ctrl_c)
        {
            std::fprintf(stderr, "raw ETX did not record ctrl+c termination\n");
            return EXIT_FAILURE;
        }
        pump.terminate_input(reason);
        const auto *completed_request =
            reinterpret_cast<const CONSOLE_READCONSOLE_MSG *>(last_completed.body + sizeof(CONSOLE_MSG_HEADER));
        if (pump.pending() || last_completed.complete.IoStatus.Status != corehost::coreio::error::status_alerted ||
            completed_request->NumBytes != 0 || !kernel.input().empty())
        {
            std::fprintf(stderr, "raw ETX cooked read termination failed\n");
            return EXIT_FAILURE;
        }
    }

    // 多个挂起读请求共享同一批缓冲输入时，一次 complete_pending 必须继续
    // 完成后续请求，不能等下一次外部输入唤醒。
    {
        kernel.state().input_mode = 0;
        kernel.input().clear();
        corehost::coreio::io_msg first_raw{};
        corehost::coreio::io_msg second_raw{};
        first_raw.descriptor.Function = CONSOLE_IO_RAW_READ;
        first_raw.descriptor.OutputSize = 1;
        second_raw.descriptor.Function = CONSOLE_IO_RAW_READ;
        second_raw.descriptor.OutputSize = 1;
        if (pump.handle(first_raw) != corehost::coreio::request_state::pending ||
            pump.handle(second_raw) != corehost::coreio::request_state::pending)
        {
            std::fprintf(stderr, "multiple raw reads did not suspend\n");
            return EXIT_FAILURE;
        }
        kernel_ingress.feed_input(u"AB");
        pump.complete_pending();
        if (pump.pending() || last_completed.complete.IoStatus.Status != 0 ||
            last_completed.complete.IoStatus.Information != 1 || last_completed.body[0] != 'B')
        {
            std::fprintf(stderr, "complete_pending did not drain all ready reads\n");
            return EXIT_FAILURE;
        }
    }

    // Processed VT Ctrl+C must complete a pending line-mode RAW_READ, but
    // must not terminate a pending non-line RAW_READ.
    {
        kernel.state().input_mode =
            corehost::interop::win32::enable_line_input | corehost::interop::win32::enable_processed_input;
        kernel.input().clear();
        corehost::coreio::io_msg raw_line{};
        raw_line.descriptor.Function = CONSOLE_IO_RAW_READ;
        raw_line.descriptor.OutputSize = 1;
        if (pump.handle(raw_line) != corehost::coreio::request_state::pending || !pump.pending())
        {
            std::fprintf(stderr, "raw line read did not suspend\n");
            return EXIT_FAILURE;
        }
        kernel_ingress.feed_input(u"\x03");
        const auto reason = kernel.api().take_input_termination();
        if (reason != corehost::consoleapi::read_termination::ctrl_c)
        {
            std::fprintf(stderr, "raw line ETX did not record ctrl+c\n");
            return EXIT_FAILURE;
        }
        pump.terminate_input(reason);
        if (pump.pending() || last_completed.complete.IoStatus.Status != corehost::coreio::error::status_alerted ||
            last_completed.complete.IoStatus.Information != 0 || !kernel.input().empty())
        {
            std::fprintf(stderr, "line-mode RAW_READ was not terminated by VT Ctrl+C\n");
            return EXIT_FAILURE;
        }

        kernel.state().input_mode = corehost::interop::win32::enable_processed_input;
        kernel.input().clear();
        corehost::coreio::io_msg raw_unbuffered{};
        raw_unbuffered.descriptor.Function = CONSOLE_IO_RAW_READ;
        raw_unbuffered.descriptor.OutputSize = 1;
        if (pump.handle(raw_unbuffered) != corehost::coreio::request_state::pending)
        {
            std::fprintf(stderr, "non-line raw read did not suspend\n");
            return EXIT_FAILURE;
        }
        kernel_ingress.feed_input(u"\x03");
        const auto unbuffered_reason = kernel.api().take_input_termination();
        if (unbuffered_reason != corehost::consoleapi::read_termination::ctrl_c)
        {
            std::fprintf(stderr, "non-line raw ETX did not record ctrl+c\n");
            return EXIT_FAILURE;
        }
        pump.terminate_input(unbuffered_reason);
        if (!pump.pending())
        {
            std::fprintf(stderr, "non-line RAW_READ was incorrectly terminated by Ctrl+C\n");
            return EXIT_FAILURE;
        }
        pump.terminate_input(corehost::consoleapi::read_termination::handle_closing);
        if (pump.pending())
        {
            std::fprintf(stderr, "non-line RAW_READ cleanup failed\n");
            return EXIT_FAILURE;
        }
    }

    // A retry after SetConsoleMode changes line input must update the queued
    // pending kind so later termination clears the cooked-read ownership.
    {
        kernel.state().input_mode = 0;
        kernel.input().clear();
        auto first = make_read_console_message(42, 1, 3);
        if (pump.handle(first) != corehost::coreio::request_state::pending)
        {
            std::fprintf(stderr, "unbuffered console read did not suspend\n");
            return EXIT_FAILURE;
        }
        kernel.state().input_mode = corehost::interop::win32::enable_line_input;
        kernel_ingress.feed_input(u"A");
        pump.complete_pending();
        if (!pump.pending())
        {
            std::fprintf(stderr, "changed-mode console read did not stay pending\n");
            return EXIT_FAILURE;
        }
        pump.terminate_input(corehost::consoleapi::read_termination::ctrl_break);
        if (pump.pending() || last_completed.complete.IoStatus.Status != corehost::coreio::error::status_alerted)
        {
            std::fprintf(stderr, "changed-mode console read termination failed\n");
            return EXIT_FAILURE;
        }

        auto second = make_read_console_message(43, 2, 3);
        if (pump.handle(second) != corehost::coreio::request_state::pending)
        {
            std::fprintf(stderr, "second cooked read did not suspend\n");
            return EXIT_FAILURE;
        }
        kernel_ingress.feed_input(u"B\r");
        pump.complete_pending();
        const auto *completed_request =
            reinterpret_cast<const CONSOLE_READCONSOLE_MSG *>(last_completed.body + sizeof(CONSOLE_MSG_HEADER));
        const auto *output = reinterpret_cast<const char16_t *>(last_completed.body + sizeof(CONSOLE_MSG_HEADER) +
                                                                sizeof(CONSOLE_READCONSOLE_MSG));
        if (pump.pending() || last_completed.complete.IoStatus.Status != 0 ||
            completed_request->NumBytes != 3 * sizeof(char16_t) || output[0] != u'B' || output[1] != u'\r' ||
            output[2] != u'\n')
        {
            std::fprintf(stderr, "cooked ownership was not released after pending-kind refresh\n");
            return EXIT_FAILURE;
        }
    }

    std::printf("console server frame pump test passed\n");
    return EXIT_SUCCESS;
}

#include "console_connection_ingress.hpp"
#include "testing/console_kernel.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"
#include "console_server_frame_pump.hpp"
#include "console_server_ingress.hpp"

#include "win32/event.hpp"

#include <cstdio>
#include <cstdlib>

#include <Windows.h>

int main()
{
    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{20, 2}, processes, objects, window, payload, input_event.view()};
    kernel.state().input_mode &= ~0x0002;
    corehost::console::console_kernel_ingress kernel_ingress{kernel.context(), kernel.api()};
    corehost::conpty::console_connection_ingress<corehost::coreio::server_connection> connection{
        win32::handle_view{}, kernel.processes(), objects};
    corehost::conpty::console_raw_ingress raw{kernel.context()};
    corehost::conpty::console_server_ingress<corehost::coreio::server_connection> server{connection, kernel_ingress,
                                                                                         raw, win32::handle_view{}};
    corehost::conpty::console_server_frame_pump<corehost::coreio::server_connection> pump{server};
    win32::event completion_event{win32::create_tag, false, false};
    const auto completion = completion_event.view();

    corehost::coreio::io_msg message{};
    message.descriptor.Function = CONSOLE_IO_RAW_READ;
    message.descriptor.OutputSize = sizeof(message.body);

    pump.handle(message, completion);
    if (!pump.pending())
    {
        std::fprintf(stderr, "raw frame was not suspended\n");
        return EXIT_FAILURE;
    }

    kernel_ingress.feed_input(u"P");
    if (!pump.complete_pending() || message.complete.IoStatus.Status != 0 ||
        message.complete.IoStatus.Information != 1 || message.body[0] != 'P')
    {
        std::fprintf(stderr, "frame pending completion failed\n");
        return EXIT_FAILURE;
    }

    if (pump.complete_pending() || pump.pending())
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

    pump.handle(console_message, completion);
    if (!pump.pending())
    {
        std::fprintf(stderr, "console read frame was not suspended\n");
        return EXIT_FAILURE;
    }

    kernel.input().push(corehost::consoleinput::input_event{
        corehost::consoleinput::key_event{u'\r'},
    });
    if (!pump.complete_pending() || console_message.complete.IoStatus.Status != 0 ||
        console_request->NumBytes != sizeof(char16_t) ||
        *reinterpret_cast<const char16_t *>(console_message.body + sizeof(CONSOLE_MSG_HEADER) +
                                            sizeof(CONSOLE_READCONSOLE_MSG)) != u'\r')
    {
        std::fprintf(stderr, "console pending read completion failed: status=%08x bytes=%u body=%04x pending=%d\n",
                     static_cast<unsigned>(console_message.complete.IoStatus.Status),
                     static_cast<unsigned>(console_request->NumBytes), static_cast<unsigned>(console_message.body[0]),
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
    pump.handle(cancel_message, completion);
    if (!pump.cancel_pending_api() ||
        cancel_message.complete.IoStatus.Status != corehost::coreio::error::status_alerted)
    {
        std::fprintf(stderr, "console pending cancel failed\n");
        return EXIT_FAILURE;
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
        pump.handle(drain_message, completion);
        if (!pump.pending())
        {
            std::fprintf(stderr, "drain regression: raw frame was not suspended\n");
            return EXIT_FAILURE;
        }

        // 2) 之后又有输入到达（新的帧把它带进来）。
        corehost::consoleinput::input_event typed{};
        typed.reset(corehost::consoleinput::input_event_type::text);
        typed.text().push_back(u'Z');
        kernel.input().push(std::move(typed));

        // 3) 收尾：输入非空就完成挂起帧。
        if (kernel.input().empty())
        {
            std::fprintf(stderr, "drain regression: input should be readable\n");
            return EXIT_FAILURE;
        }
        if (!pump.complete_pending())
        {
            std::fprintf(stderr, "drain regression: pending frame was not completed after draining\n");
            return EXIT_FAILURE;
        }
        if (pump.pending())
        {
            std::fprintf(stderr, "drain regression: pump still pending\n");
            return EXIT_FAILURE;
        }
        if (drain_message.complete.IoStatus.Status != 0 || drain_message.complete.IoStatus.Information == 0)
        {
            std::fprintf(stderr, "drain regression: bad completion status=%08x info=%llu\n",
                         static_cast<unsigned>(drain_message.complete.IoStatus.Status),
                         static_cast<unsigned long long>(drain_message.complete.IoStatus.Information));
            return EXIT_FAILURE;
        }
    }

    std::printf("console server frame pump test passed\n");
    return EXIT_SUCCESS;
}

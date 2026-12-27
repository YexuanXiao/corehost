// 端到端验证：ConPTY 输入线程收到 Win32 Input Mode 的 Ctrl+C 后，
// 控制事件必须穿过 console_api 的延迟状态并交付到真实客户端控制处理函数。
#include "conpty_app.hpp"
#include "window_client_process.hpp"
#include "win32_transport.hpp"
#include "control_event_client.hpp"

#include "ntapi/condrv.hpp"
#include "win32/event.hpp"
#include "win32/wait.hpp"

#include <Windows.h>

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <thread>

namespace
{
HANDLE create_pipe_read()
{
    HANDLE read = nullptr;
    HANDLE write = nullptr;
    if (::CreatePipe(&read, &write, nullptr, 0) == FALSE)
    {
        return nullptr;
    }
    ::CloseHandle(write);
    return read;
}
} // namespace

int main()
{
    win32::handle server = condrv::create_server_handle();
    if (!server.valid())
    {
        std::fprintf(stderr, "conpty server creation failed\n");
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
        corehost::interop::cell_extent{40, 10},
        corehost::config::text_measurement::graphemes,
        true,
        false};
    std::thread worker{[&app] { app.run(); }};

    DWORD exit_code = 0;
    bool waited = false;
    try
    {
        const auto path = control_event_client_path();
        if (path.empty())
        {
            throw std::runtime_error("control client path unavailable");
        }
        std::u16string command_line{u"\""};
        command_line += path;
        command_line += u"\" --wait";
        corehost::window::window_client_process client{server.view(), u"conpty-control-event-test", command_line, {}};
        ::Sleep(300);

        const char ctrl_c[] = "\x1b[67;46;3;1;8;1_";
        DWORD written = 0;
        if (::WriteFile(input_write, ctrl_c, sizeof(ctrl_c) - 1, &written, nullptr) == FALSE ||
            written != sizeof(ctrl_c) - 1)
        {
            client.terminate();
            throw std::runtime_error("writing ConPTY input failed");
        }

        const auto wait = win32::wait_one(client.process(), 15000);
        waited = wait.signaled();
        if (waited)
        {
            (void)::GetExitCodeProcess(client.process().get(), &exit_code);
        }
        else
        {
            client.terminate();
        }
    }
    catch (const std::exception &error)
    {
        std::fprintf(stderr, "conpty control event client failed: %s\n", error.what());
        app.request_stop();
        worker.join();
        return EXIT_FAILURE;
    }

    app.request_stop();
    worker.join();

    ::CloseHandle(input_read);
    ::CloseHandle(input_write);
    ::CloseHandle(output_read);
    ::CloseHandle(output_write);
    ::CloseHandle(signal_read);
    ::CloseHandle(signal_write);

    if (!waited)
    {
        std::fprintf(stderr, "conpty control event client did not exit\n");
        return EXIT_FAILURE;
    }
    if (exit_code != 0)
    {
        std::fprintf(stderr, "conpty control event client exit code 0x%08lX\n", exit_code);
        return EXIT_FAILURE;
    }

    std::printf("conpty control event delivery passed\n");
    return EXIT_SUCCESS;
}

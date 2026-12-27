// 端到端验证：真实控制台客户端调用 GenerateConsoleCtrlEvent，控制台主机必须
// 把控制事件交付到该客户端，而不是只把事件留在内部队列里。
#include "defterm/defterm_app.hpp"
#include "window_client_process.hpp"
#include "win32_transport.hpp"
#include "control_event_client.hpp"

#include "ntapi/condrv.hpp"

#include <Windows.h>
#include "win32/wait.hpp"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <thread>

int main()
{
    win32::handle server = condrv::create_server_handle();
    if (!server.valid())
    {
        std::fprintf(stderr, "defterm server creation failed\n");
        return EXIT_FAILURE;
    }

    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::set_server_info(server.view(), input_event.view());
    win32::event transport_stop{win32::create_tag, true, false};
    corehost::coreio::win32_transport transport{server.view(), input_event.view(), transport_stop.view()};

    corehost::coreio::process_registry processes;
    corehost::defterm::defterm_app<corehost::coreio::win32_transport> app{transport,
                                                                          processes,
                                                                          server.view(),
                                                                          nullptr,
                                                                          corehost::interop::cell_extent{40, 10},
                                                                          corehost::config::text_measurement::graphemes,
                                                                          true,
                                                                          input_event.view()};
    std::thread worker{[&app] {
        corehost::defterm::defterm_app<corehost::coreio::win32_transport>::shutdown_guard lifecycle{app};
        app.run();
    }};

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
        command_line += u"\"";
        corehost::window::window_client_process client{server.view(), u"control-event-test", command_line, {}};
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
        std::fprintf(stderr, "control event client launch failed: %s\n", error.what());
        app.request_stop();
        worker.join();
        return EXIT_FAILURE;
    }

    app.request_stop();
    worker.join();

    if (!waited)
    {
        std::fprintf(stderr, "control event client did not exit\n");
        return EXIT_FAILURE;
    }
    if (exit_code != 0)
    {
        std::fprintf(stderr, "control event client exit code 0x%08lX\n", exit_code);
        return EXIT_FAILURE;
    }

    std::printf("defterm control event delivery passed\n");
    return EXIT_SUCCESS;
}

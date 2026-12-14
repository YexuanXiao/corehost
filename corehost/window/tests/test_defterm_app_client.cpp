// defterm 的 console-only 路径必须能真正服务一个 CLI 客户端。
// 此前的 test_defterm_app 只启停 app、从不接客户端，因此这条路径没有覆盖。
// 这里用真实 cmd.exe 通过 ConDrv 连接 defterm_app，断言它正常启动并退出
// （退出码 0，而不是崩溃码）。
#include "defterm/defterm_app.hpp"
#include "window_client_process.hpp"
#include "win32_transport.hpp"

#include "ntapi/condrv.hpp"

#include <Windows.h>
#include "win32/wait.hpp"

#include <cstdio>
#include <cstdlib>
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
    win32::event server_event{win32::create_tag, true, false};
    win32::event transport_stop{win32::create_tag, true, false};
    corehost::coreio::win32_transport transport{server.view(), server_event.view(), transport_stop.view()};

    corehost::coreio::process_registry processes;
    corehost::config::corehost_config config{};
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
    try
    {
        std::u16string command_line{u"cmd.exe /c echo hello"};
        constexpr char16_t title_text[] = u"defterm-test";
        const win32::u16cstring_view title_view{title_text, std::size(title_text) - 1};
        corehost::window::window_client_process client{server.view(), title_view, command_line, {}, config};
        const auto wait = win32::wait_one(client.process(), 15000);
        if (!wait.signaled())
        {
            std::fprintf(stderr, "client wait failed\\n");
        }
        (void)::GetExitCodeProcess(client.process().get(), &exit_code);
    }
    catch (const std::exception &error)
    {
        std::fprintf(stderr, "client creation failed: %s\n", error.what());
        app.request_stop();
        worker.join();
        return EXIT_FAILURE;
    }

    app.request_stop();
    worker.join();

    if (exit_code != 0)
    {
        std::fprintf(stderr, "client exit code 0x%08lX\n", exit_code);
        return EXIT_FAILURE;
    }

    std::printf("defterm app real client passed\n");
    return EXIT_SUCCESS;
}

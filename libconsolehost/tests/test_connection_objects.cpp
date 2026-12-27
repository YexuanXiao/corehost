// condrv_objects 的发布时机：
//   - fixed connection（COM handoff 已完成 CONNECT）构造后，当前对象 id 立即可见；
//   - server connection 在 accept 之前保持全 0；
//   - 对象关闭后 id 清零，句柄值仍保留（句柄属于连接本身）。

#include "console_connection_ingress.hpp"
#include "win32/event.hpp"

#include <cstdio>
#include <cstdlib>

#include <Windows.h>

namespace
{
int failures = 0;

void check(bool condition, const char *what)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}
} // namespace

int main()
{
    HANDLE input_read = nullptr;
    HANDLE input_write = nullptr;
    HANDLE output_read = nullptr;
    HANDLE output_write = nullptr;
    if (::CreatePipe(&input_read, &input_write, nullptr, 0) == FALSE ||
        ::CreatePipe(&output_read, &output_write, nullptr, 0) == FALSE)
    {
        std::fprintf(stderr, "CreatePipe failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::process_registry processes;

    // 1) fixed connection：COM handoff 已登记首个进程，构造即发布。
    {
        processes.add(42);
        corehost::coreio::condrv_objects objects;
        corehost::consolehost::console_connection_ingress<corehost::coreio::fixed_connection> ingress{
            corehost::coreio::fixed_connection{win32::handle_view{}, win32::handle_view{input_read},
                                               win32::handle_view{output_write}},
            processes, objects};

        check(ingress.connected(), "fixed connection must start connected");
        check(objects.input_object == reinterpret_cast<std::uintptr_t>(input_read), "fixed input object published");
        check(objects.input_objects.size() == 1 && objects.input_objects[0] == objects.input_object,
              "fixed input object list published");
        check(objects.output_objects.size() == 1 &&
                  objects.output_objects[0] == reinterpret_cast<std::uintptr_t>(output_write),
              "fixed output object list published");
        check(objects.alternate_objects.empty(), "alternate object list must start empty");

        // 关闭输入对象：id 清零，句柄保留。
        corehost::coreio::io_msg close{};
        close.descriptor.Function = CONSOLE_IO_CLOSE_OBJECT;
        close.descriptor.Object = static_cast<ULONG_PTR>(objects.input_object);
        check(ingress.handle(close), "close object must succeed");
        check(objects.input_object == 0 && objects.input_objects.empty(), "closed object id must be cleared");
        close.descriptor.Object = static_cast<ULONG_PTR>(objects.output_objects[0]);
        check(ingress.handle(close), "close output object must succeed");
        check(objects.output_objects.empty() && objects.alternate_objects.empty(),
              "closed output object id must be cleared");
    }

    // 2) fixed connection（COM handoff）：首个进程使用借用 handle，后续
    // 进程仍可用保留的 server handle 创建独立 handle 对。
    {
        corehost::coreio::process_registry local_processes;
        local_processes.add(123);
        win32::handle server = condrv::create_server_handle();
        win32::event server_event{win32::create_tag, true, false};
        if (server.valid())
        {
            corehost::coreio::set_server_info(server.view(), server_event.view());
        }
        check(server.valid(), "real ConDrv server creation failed");
        if (server.valid())
        {
            corehost::coreio::condrv_objects objects;
            corehost::consolehost::console_connection_ingress<corehost::coreio::fixed_connection> ingress{
                corehost::coreio::fixed_connection{server.view(), win32::handle_view{input_read},
                                                   win32::handle_view{output_write}},
                local_processes, objects};
            check(objects.input_objects.size() == 1 && objects.output_objects.size() == 1,
                  "fixed handoff first process must use borrowed handles");
            const auto first_input = objects.input_objects[0];
            const auto first_output = objects.output_objects[0];

            corehost::coreio::io_msg second{};
            second.descriptor.Function = CONSOLE_IO_CONNECT;
            second.descriptor.Process = 124;
            second.descriptor.InputSize = 0;
            check(ingress.handle(second), "fixed connection second connect failed");
            check(objects.input_objects.size() == 2 && objects.output_objects.size() == 2,
                  "fixed connection must create handles for a later process");
            check(objects.input_objects[1] != first_input && objects.output_objects[1] != first_output,
                  "later fixed-connection process must get distinct handles");
        }
    }

    // 3) server connection：accept 之前 objects 保持全 0。
    {
        corehost::coreio::condrv_objects objects;
        corehost::consolehost::console_connection_ingress<corehost::coreio::server_connection> ingress{
            win32::handle_view{}, processes, objects};

        check(!ingress.connected(), "server connection must start disconnected");
        check(objects.input_object == 0, "server input must stay unpublished");
        check(objects.input_objects.empty() && objects.output_objects.empty() && objects.alternate_objects.empty(),
              "server object lists must stay unpublished");
    }

    // 4) server connection：每个进程拥有独立的初始 handle 对，断开只移除自己的对象。
    {
        win32::handle server = condrv::create_server_handle();
        check(server.valid(), "real ConDrv server creation failed");
        if (server.valid())
        {
            win32::event server_event{win32::create_tag, true, false};
            corehost::coreio::set_server_info(server.view(), server_event.view());
            corehost::coreio::condrv_objects objects;
            corehost::consolehost::console_connection_ingress<corehost::coreio::server_connection> ingress{
                server.view(), processes, objects};

            corehost::coreio::io_msg first{};
            first.descriptor.Function = CONSOLE_IO_CONNECT;
            first.descriptor.Process = 111;
            first.descriptor.InputSize = 0;
            check(ingress.handle(first), "server first connect failed");
            check(objects.input_objects.size() == 1 && objects.output_objects.size() == 1,
                  "server first connect must publish one handle pair");
            const auto first_input = objects.input_objects[0];
            const auto first_output = objects.output_objects[0];

            corehost::coreio::io_msg second{};
            second.descriptor.Function = CONSOLE_IO_CONNECT;
            second.descriptor.Process = 222;
            second.descriptor.InputSize = 0;
            check(ingress.handle(second), "server second connect failed");
            check(objects.input_objects.size() == 2 && objects.output_objects.size() == 2,
                  "server second connect must publish a distinct handle pair");
            check(objects.input_objects[0] != objects.input_objects[1] &&
                      objects.output_objects[0] != objects.output_objects[1],
                  "server process handle pairs must be distinct");

            corehost::coreio::io_msg disconnect{};
            disconnect.descriptor.Function = CONSOLE_IO_DISCONNECT;
            disconnect.descriptor.Process = 111;
            check(ingress.handle(disconnect), "server first disconnect failed");
            check(objects.input_objects.size() == 1 && objects.output_objects.size() == 1,
                  "disconnecting one process must remove only its handles");
            check(objects.input_objects[0] != first_input && objects.output_objects[0] != first_output,
                  "disconnected process handle ids must no longer be published");
        }
    }

    ::CloseHandle(input_read);
    ::CloseHandle(input_write);
    ::CloseHandle(output_read);
    ::CloseHandle(output_write);

    if (failures != 0)
    {
        std::fprintf(stderr, "connection objects test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("connection objects test passed\n");
    return EXIT_SUCCESS;
}

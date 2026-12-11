// condrv_objects 的发布时机：
//   - fixed connection（COM handoff 已完成 CONNECT）构造后，五元组立即可见；
//   - server connection 在 accept 之前保持全 0；
//   - 对象关闭后 id 清零，句柄值仍保留（句柄属于连接本身）。

#include "console_connection_ingress.hpp"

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

    // 1) fixed connection：构造即发布。
    {
        corehost::coreio::condrv_objects objects;
        corehost::conpty::console_connection_ingress<corehost::coreio::fixed_connection> ingress{
            corehost::coreio::fixed_connection{win32::handle_view{}, win32::handle_view{input_read},
                                               win32::handle_view{output_write}},
            processes, objects};

        check(objects.input_object == reinterpret_cast<std::uintptr_t>(input_read), "fixed input object published");
        check(objects.input_handle == reinterpret_cast<std::uintptr_t>(input_read), "fixed input handle published");
        check(objects.output_object == reinterpret_cast<std::uintptr_t>(output_write), "fixed output object published");
        check(objects.output_handle == reinterpret_cast<std::uintptr_t>(output_write), "fixed output handle published");
        check(objects.alternate_object == 0, "alternate object must start empty");

        corehost::coreio::io_msg connect{};
        connect.descriptor.Function = CONSOLE_IO_CONNECT;
        connect.descriptor.Process = 42;
        check(ingress.handle(connect) && ingress.connected(), "fixed connection must accept CONNECT");

        // 关闭输入对象：id 清零，句柄保留。
        corehost::coreio::io_msg close{};
        close.descriptor.Function = CONSOLE_IO_CLOSE_OBJECT;
        close.descriptor.Object = static_cast<ULONG_PTR>(objects.input_object);
        check(ingress.handle(close), "close object must succeed");
        check(objects.input_object == 0, "closed object id must be cleared");
        check(objects.input_handle == reinterpret_cast<std::uintptr_t>(input_read),
              "underlying handle must survive object close");
    }

    // 2) server connection：accept 之前 objects 保持全 0。
    {
        corehost::coreio::condrv_objects objects;
        corehost::conpty::console_connection_ingress<corehost::coreio::server_connection> ingress{win32::handle_view{},
                                                                                                  processes, objects};

        check(!ingress.connected(), "server connection must start disconnected");
        check(objects.input_object == 0 && objects.input_handle == 0, "server input must stay unpublished");
        check(objects.output_object == 0 && objects.output_handle == 0, "server output must stay unpublished");
        check(objects.alternate_object == 0, "server alternate must stay unpublished");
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

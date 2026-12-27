// CONNECT 的三个原子步骤必须按固定顺序执行：
//   1. register_client  登记进程
//   2. 调用方初始化控制台
//   3. accept_client    分配句柄并准备完成
//
// 这个测试用固定连接和假 pipe，验证：
//   - 登记之后、完成之前进程已经在册；
//   - 完成之前连接信息尚未回填（完成晚于登记）；
//   - 连接完成后客户端在册、连接信息已回填；
//   - 第二个 CONNECT 只登记新进程，不重复登记；
//   - DISCONNECT 只移除对应进程。

#include "console_connection_ingress.hpp"
#include "testing/console_kernel.hpp"
#include "win32/event.hpp"

#include <cstdio>
#include <cstdlib>

#include <Windows.h>

namespace
{

int failures = 0;

void check(bool condition, const char *message)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

constexpr unsigned long first_client = 123;
constexpr unsigned long second_client = 124;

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

    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    win32::handle server = condrv::create_server_handle();
    win32::event server_event{win32::create_tag, true, false};
    if (server.valid())
    {
        corehost::coreio::set_server_info(server.view(), server_event.view());
    }
    check(server.valid(), "real ConDrv server creation failed");
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{8, 2}, processes, objects, window, payload, input_event.view()};
    corehost::consolehost::console_connection_ingress<corehost::coreio::server_connection> ingress{
        server.view(), kernel.processes(), objects};

    corehost::coreio::io_msg connect{};
    connect.descriptor.Function = CONSOLE_IO_CONNECT;
    connect.descriptor.Process = first_client;
    connect.descriptor.InputSize = 0;

    // 步骤 1：登记。此时进程必须在册，但连接还不能完成。
    ingress.register_connect(connect);
    const bool registered_before_init = kernel.processes().contains(first_client);
    const bool completion_pending_during_init =
        connect.complete.IoStatus.Information != sizeof(CD_CONNECTION_INFORMATION);

    // 步骤 2（初始化）在这里由调用方执行；测试用占位语句表示顺序位置。
    // 步骤 3：分配句柄并准备完成。
    ingress.accept_connect(connect);

    check(registered_before_init, "process was not registered by register_connect");
    check(completion_pending_during_init, "connection was completed before accept_connect");
    check(ingress.connected(), "ingress is not connected");
    check(connect.complete.IoStatus.Status == 0, "connect status is not success");
    check(connect.complete.IoStatus.Information == sizeof(CD_CONNECTION_INFORMATION),
          "connect did not return connection information");
    check(kernel.processes().contains(first_client), "first client missing after connect");
    check(kernel.processes().size() == 1, "unexpected process count after first connect");

    // 第二个 CONNECT：同一个入口走"登记 + 完成"两步。
    corehost::coreio::io_msg second{};
    second.descriptor.Function = CONSOLE_IO_CONNECT;
    second.descriptor.Process = second_client;
    second.descriptor.InputSize = 0;
    check(ingress.handle(second), "second connect failed");
    check(second.complete.IoStatus.Information == sizeof(CD_CONNECTION_INFORMATION),
          "second connect did not return connection information");
    check(kernel.processes().contains(first_client), "first client lost after second connect");
    check(kernel.processes().contains(second_client), "second client missing after connect");
    check(kernel.processes().size() == 2, "unexpected process count after second connect");

    corehost::coreio::io_msg disconnect{};
    disconnect.descriptor.Function = CONSOLE_IO_DISCONNECT;
    disconnect.descriptor.Process = second_client;
    check(ingress.handle(disconnect), "disconnect failed");
    check(kernel.processes().contains(first_client), "disconnect removed the wrong client");
    check(!kernel.processes().contains(second_client), "disconnected client still registered");
    check(kernel.processes().size() == 1, "unexpected process count after disconnect");

    // 最后一个进程断开后，连接初始 input/output 对象也不再对外有效。
    disconnect.descriptor.Process = first_client;
    check(ingress.handle(disconnect), "last disconnect failed");
    check(objects.input_object == 0 && objects.input_objects.empty() && objects.output_objects.empty() &&
              objects.alternate_objects.empty(),
          "last disconnect must clear published objects");

    ::CloseHandle(input_read);
    ::CloseHandle(input_write);
    ::CloseHandle(output_read);
    ::CloseHandle(output_write);

    if (failures != 0)
    {
        std::fprintf(stderr, "connect order test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("connect order test passed\n");
    return EXIT_SUCCESS;
}

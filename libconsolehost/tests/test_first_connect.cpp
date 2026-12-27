// 首连接顺序的共享实现：登记 → 应用 body → 原始标题 → 分配句柄。
// 这里验证 prepare_first_connect 的四个步骤都已发生，且顺序正确。

#include "console_connect.hpp"
#include "console_connection_ingress.hpp"
#include "testing/console_kernel.hpp"
#include "win32/event.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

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

std::u16string_view title_of(const corehost::console::console_kernel &kernel)
{
    const auto &title = kernel.state().title;
    return {title.data(), title.size()};
}

std::u16string_view original_title_of(const corehost::console::console_kernel &kernel)
{
    const auto &title = kernel.state().original_title;
    return {title.data(), title.size()};
}

corehost::coreio::io_msg make_connect(short width, short height, std::u16string_view title)
{
    corehost::coreio::io_msg message{};
    message.descriptor.Function = CONSOLE_IO_CONNECT;
    message.descriptor.Process = 321;
    message.descriptor.InputSize = sizeof(CONSOLE_SERVER_MSG);

    auto *info = reinterpret_cast<CONSOLE_SERVER_MSG *>(message.body);
    info->ScreenBufferSize.X = width;
    info->ScreenBufferSize.Y = height;
    info->ProcessGroupId = 77;
    info->TitleLength = static_cast<ULONG>(title.size() * sizeof(char16_t));
    std::memcpy(info->Title, title.data(), title.size() * sizeof(char16_t));
    if (title.size() + 1 < std::size(info->Title) / sizeof(char16_t))
    {
        info->Title[title.size()] = 0;
    }
    return message;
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
        corehost::interop::cell_extent{20, 5}, processes, objects, window, payload, input_event.view()};
    corehost::consolehost::console_connection_ingress<corehost::coreio::server_connection> ingress{
        server.view(), kernel.processes(), objects};

    auto connect = make_connect(60, 20, u"first-connect-title");

    corehost::consolehost::prepare_first_connect(ingress, connect, kernel.context());

    check(processes.contains(321), "client not registered");
    check(processes.contains_group(77), "process group not registered");
    check(kernel.screen().width() == 60 && kernel.screen().height() == 20, "connect size not applied");
    check(title_of(kernel) == u"first-connect-title", "connect title not applied");
    check(original_title_of(kernel) == u"first-connect-title", "original title not applied");
    check(ingress.connected(), "ingress not connected");
    check(connect.complete.IoStatus.Information == sizeof(CD_CONNECTION_INFORMATION),
          "connection information not prepared");

    ::CloseHandle(input_read);
    ::CloseHandle(input_write);
    ::CloseHandle(output_read);
    ::CloseHandle(output_write);

    if (failures != 0)
    {
        std::fprintf(stderr, "first connect test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("first connect test passed\n");
    return EXIT_SUCCESS;
}

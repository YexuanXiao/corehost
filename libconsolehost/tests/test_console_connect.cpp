// defterm 的控制台初始状态来自 CONNECT 消息（CONSOLE_SERVER_MSG）。
// 这里直接构造一条 CONNECT，验证尺寸与标题确实被写进控制台状态。
#include "console_connect.hpp"

#include "testing/console_kernel.hpp"
#include "condrv_io.hpp"
#include "input_payload.hpp"

#include <Windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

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

corehost::coreio::io_msg make_connect(short width, short height, std::u16string_view title)
{
    corehost::coreio::io_msg message{};
    message.descriptor.Function = CONSOLE_IO_CONNECT;
    message.descriptor.InputSize = sizeof(CONSOLE_SERVER_MSG);

    auto *info = reinterpret_cast<CONSOLE_SERVER_MSG *>(message.body);
    info->ScreenBufferSize.X = width;
    info->ScreenBufferSize.Y = height;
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
    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{20, 5}, processes, objects, window, payload, input_event.view()};

    // 1) CONNECT 里的尺寸与标题必须生效。
    auto connect = make_connect(40, 10, u"defterm-title");
    corehost::consolehost::apply_connect_info(connect, kernel.context());
    check(kernel.screen().width() == 40 && kernel.screen().height() == 10, "connect size applied");
    check(title_of(kernel) == u"defterm-title", "connect title applied");
    check(kernel.state().output.take_title_changed(), "connect title reports a change");

    // 2) 重复应用同样的信息不再报告标题变化（避免每帧重设窗口标题）。
    corehost::consolehost::apply_connect_info(connect, kernel.context());
    check(!kernel.state().output.take_title_changed(), "re-applying the same title reports nothing");

    // 3) 没有 info 的消息（InputSize 太小）不改动状态。
    corehost::coreio::io_msg empty{};
    empty.descriptor.Function = CONSOLE_IO_CONNECT;
    empty.descriptor.InputSize = 0;
    corehost::consolehost::apply_connect_info(empty, kernel.context());
    check(kernel.screen().width() == 40, "message without info leaves the size alone");
    check(title_of(kernel) == u"defterm-title", "message without info leaves the title alone");

    if (failures != 0)
    {
        std::fprintf(stderr, "%d failures\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("defterm connect info test passed\n");
    return EXIT_SUCCESS;
}

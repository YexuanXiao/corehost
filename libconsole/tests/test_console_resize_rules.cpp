// SetConsoleScreenBufferSize / SetConsoleWindowInfo 的 Win32 规则：
//   - 缓冲区不能小于窗口，否则 ERROR_INVALID_PARAMETER，且状态不变；
//   - 窗口必须完全落在缓冲区里，越界失败；不会隐式扩容缓冲区；
//   - Relative 模式的负偏移合法（用于滚动窗口）；
//   - 绝对坐标要求非负。

#include "console_api.hpp"
#include "testing/console_kernel.hpp"

#include <cstdio>
#include <cstdlib>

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

struct fixture
{
    corehost::screen::screen_buffer buffer{corehost::interop::cell_extent{8, 2}};
    corehost::console::console_state state{8, 2};
    win32::event input_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state input_state_storage;
    corehost::consoleinput::input_channel input{input_state_storage, input_event.view()};
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::coreio::process_registry processes;
    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    corehost::consoleapi::host_console_api api{buffer, state,     input,   objects,
                                               window, processes, payload, corehost::console::host_console_surface{}};

    void set_buffer_size(SHORT width, SHORT height)
    {
        corehost::coreio::io_msg message{};
        message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SETSCREENBUFFERSIZE_MSG);
        message.descriptor.OutputSize = sizeof(message.body);
        auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
        header->ApiNumber = ConsolepSetScreenBufferSize;
        auto *request = reinterpret_cast<CONSOLE_SETSCREENBUFFERSIZE_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
        request->Size = COORD{width, height};
        api.handle(message);
        status = message.complete.IoStatus.Status;
    }

    void set_window(bool absolute, SHORT left, SHORT top, SHORT right, SHORT bottom)
    {
        corehost::coreio::io_msg message{};
        message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SETWINDOWINFO_MSG);
        message.descriptor.OutputSize = sizeof(message.body);
        auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
        header->ApiNumber = ConsolepSetWindowInfo;
        auto *request = reinterpret_cast<CONSOLE_SETWINDOWINFO_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
        request->Absolute = absolute ? TRUE : FALSE;
        request->Window = SMALL_RECT{left, top, right, bottom};
        api.handle(message);
        status = message.complete.IoStatus.Status;
    }

    std::int32_t status{};
};
} // namespace

int main()
{
    namespace interop = corehost::interop;

    fixture f;

    // 1) 缓冲区不能小于窗口：8x2 的窗口拒绝 6x2。
    f.set_buffer_size(6, 2);
    check(f.status == corehost::coreio::error::status_invalid_parameter, "shrink below window must fail");
    check(f.buffer.buffer_size() == interop::cell_extent{8, 2}, "failed resize must not change the buffer");

    // 2) 高度增长合法。
    f.set_buffer_size(8, 3);
    check(f.status == 0, "growing the buffer must succeed");
    check(f.buffer.buffer_size() == interop::cell_extent{8, 3}, "buffer size must be updated");

    // 3) 窗口必须落在缓冲区里。
    f.set_window(true, 0, 0, 3, 1);
    check(f.status == 0, "valid absolute window must succeed");
    check(f.buffer.viewport_size() == interop::cell_extent{4, 2}, "viewport must be resized");

    f.set_window(true, -1, 0, 3, 1);
    check(f.status == corehost::coreio::error::status_invalid_parameter, "negative absolute origin must fail");

    f.set_window(true, 5, 2, 9, 2);
    check(f.status == corehost::coreio::error::status_invalid_parameter, "window beyond buffer must fail");
    check(f.buffer.viewport_size() == interop::cell_extent{4, 2}, "failed window change must not move the viewport");

    // 4) Relative 的负偏移是滚动窗口的合法用法。
    f.set_window(false, 1, 1, 3, 2);
    check(f.status == 0, "relative window must succeed");
    check(f.buffer.viewport_origin() == corehost::screen::coord{1, 1}, "relative origin must move");

    f.set_window(false, -1, 0, 2, 1);
    check(f.status == 0, "negative relative offset must be allowed");
    check(f.buffer.viewport_origin() == corehost::screen::coord{0, 1}, "negative relative offset must move back");

    // 5) 光标在最后一行且后面没有单元格时，增高窗口必须把光标映射到最后一行。
    corehost::screen::screen_buffer cursor_buffer{corehost::interop::cell_extent{8, 2}};
    corehost::console::console_state cursor_state{8, 2};
    std::u16string lines;
    for (int i = 0; i < 12; ++i)
    {
        lines += u"line";
        lines.push_back(static_cast<char16_t>(u'0' + i / 10));
        lines.push_back(static_cast<char16_t>(u'0' + i % 10));
        lines += u"\r\n";
    }
    lines += u">";
    (void)cursor_buffer.write_text_lines(lines, cursor_state.measurement, cursor_state.ambiguous_is_wide,
                                         cursor_state.default_style, true, cursor_state.scroll_top(),
                                         cursor_state.scroll_bottom(), true, cursor_state.default_hyperlink);
    cursor_buffer.resize(corehost::interop::cell_extent{8, 6}, cursor_state.default_style);
    check(cursor_buffer.cursor_y() == 5, "cursor at end of line must map to the last resized row");

    if (failures != 0)
    {
        std::fprintf(stderr, "console resize rules test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("console resize rules test passed\n");
    return EXIT_SUCCESS;
}

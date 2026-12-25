// WriteConsoleOutput 的 Win32 裁剪语义：
//   - 区域可以越过缓冲区四边，函数把它裁剪到可见部分；
//   - 源单元格按原始区域的行列偏移取用，越界部分被跳过而不是右移；
//   - 完全在缓冲区外时不写任何单元格，并返回空区域。

#include "console_api.hpp"
#include "win32/event.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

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
    corehost::screen::screen_buffer buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state state{4, 2};
    win32::event input_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state input_state_storage;
    corehost::consoleinput::input_channel input{input_state_storage, input_event.view()};
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::coreio::process_registry processes;
    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    corehost::consoleapi::host_console_api api{buffer, state,     input,   objects,
                                               window, processes, payload, corehost::console::host_console_surface{}};

    int status{};
    SMALL_RECT returned{};

    // cells 按 regions 的原始矩形行优先排列。
    void write(SMALL_RECT region, std::initializer_list<char16_t> characters)
    {
        const auto width = static_cast<std::size_t>(static_cast<int>(region.Right) - region.Left + 1);
        const auto height = static_cast<std::size_t>(static_cast<int>(region.Bottom) - region.Top + 1);
        const auto count = width * height;

        corehost::coreio::io_msg message{};
        message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEOUTPUT_MSG) +
                                       count * sizeof(corehost::interop::win32::char_info);
        message.descriptor.OutputSize = sizeof(CONSOLE_WRITECONSOLEOUTPUT_MSG);
        auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
        header->ApiNumber = ConsolepWriteConsoleOutput;
        auto *request = reinterpret_cast<CONSOLE_WRITECONSOLEOUTPUT_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
        request->CharRegion = region;
        auto *cells = reinterpret_cast<corehost::interop::win32::char_info *>(
            message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEOUTPUT_MSG));
        auto index = std::size_t{0};
        auto value = characters.begin();
        for (; index < count && value != characters.end(); ++index, ++value)
        {
            cells[index] = {};
            cells[index].char_data.unicode_char = *value;
            cells[index].attributes = 0x07;
        }
        api.handle(message);
        status = message.complete.IoStatus.Status;
        returned = request->CharRegion;
    }
};
} // namespace

int main()
{
    // 1) 左上越界：裁剪到 (0,0)-(1,0)，源偏移是 (1,1)。
    {
        fixture f;
        f.write(SMALL_RECT{-1, -1, 1, 0}, {u'a', u'b', u'c', u'd', u'e', u'f'});
        check(f.status == 0, "clipped write must succeed");
        check(f.buffer.at(0, 0).primary() == u'e', "clipped write must use source offset (1,1)");
        check(f.buffer.at(1, 0).primary() == u'f', "clipped write must use source offset (2,1)");
        check(f.returned.Left == 0 && f.returned.Top == 0 && f.returned.Right == 1 && f.returned.Bottom == 0,
              "returned region must be clipped");
    }

    // 2) 右下越界：裁剪到 (2,1)-(3,1)，只取源前两格。
    {
        fixture f;
        f.write(SMALL_RECT{2, 1, 5, 2}, {u'a', u'b', u'c', u'd', u'e', u'f', u'g', u'h'});
        check(f.status == 0, "right-bottom clipped write must succeed");
        check(f.buffer.at(2, 1).primary() == u'a', "clipped write must start at the source origin");
        check(f.buffer.at(3, 1).primary() == u'b', "clipped write must not shift the source row");
        check(f.returned.Right == 3 && f.returned.Bottom == 1, "returned region must be clipped");
    }

    // 3) 完全在缓冲区外：成功但不写。
    {
        fixture f;
        f.write(SMALL_RECT{10, 10, 12, 11}, {u'a', u'b', u'c', u'd', u'e', u'f'});
        check(f.status == 0, "out-of-bounds write must succeed with an empty region");
        check(f.returned.Left == 0 && f.returned.Top == 0 && f.returned.Right == 0 && f.returned.Bottom == 0,
              "out-of-bounds write must clear the region");
        check(f.buffer.at(0, 0).text_unit() == u' ', "out-of-bounds write must not touch the buffer");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "console write output clip test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("console write output clip test passed\n");
    return EXIT_SUCCESS;
}

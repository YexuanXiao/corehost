// ReadConsoleOutput 的 Win32 裁剪语义：
//   - 区域可以越过缓冲区四边，返回裁剪后的区域；
//   - 数据按"原始区域"的行列布局放置，被裁掉的格子保持 0；
//   - 完全在缓冲区外时成功，返回空区域、数据全 0。

#include "console_api.hpp"
#include "win32/event.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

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

    std::int32_t status{};
    SMALL_RECT returned{};
    std::u16string cells;

    void read(SMALL_RECT region)
    {
        const bool valid = region.Right >= region.Left && region.Bottom >= region.Top;
        const auto width =
            valid ? static_cast<std::size_t>(static_cast<int>(region.Right) - region.Left + 1) : std::size_t{0};
        const auto height =
            valid ? static_cast<std::size_t>(static_cast<int>(region.Bottom) - region.Top + 1) : std::size_t{0};
        const auto count = width * height;

        corehost::coreio::io_msg message{};
        message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLEOUTPUT_MSG);
        message.descriptor.OutputSize =
            sizeof(CONSOLE_READCONSOLEOUTPUT_MSG) + count * sizeof(corehost::interop::win32::char_info);
        auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
        header->ApiNumber = ConsolepReadConsoleOutput;
        auto *request = reinterpret_cast<CONSOLE_READCONSOLEOUTPUT_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
        request->CharRegion = region;
        request->Unicode = TRUE;
        api.handle(message);
        status = message.complete.IoStatus.Status;
        returned = request->CharRegion;
        const auto *data = reinterpret_cast<const corehost::interop::win32::char_info *>(
            message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLEOUTPUT_MSG));
        cells.clear();
        for (std::size_t i = 0; i < count; ++i)
        {
            cells.push_back(data[i].char_data.unicode_char);
        }
    }
};
} // namespace

int main()
{
    // 1) 左上越界：可见 (0,0)-(1,0)，在原区域布局里位于第 2 行前两格。
    {
        fixture f;
        (void)f.buffer.write_text_lines(u"ABCDE", f.state.measurement, f.state.ambiguous_is_wide, f.state.default_style,
                                        false, f.state.scroll_top(), f.state.scroll_bottom(), true,
                                        f.state.default_hyperlink);
        f.read(SMALL_RECT{-1, -1, 1, 0});
        check(f.status == 0, "clipped read must succeed");
        check(f.returned.Left == 0 && f.returned.Top == 0 && f.returned.Right == 1 && f.returned.Bottom == 0,
              "read must return the clipped region");
        check(f.cells.size() == 6, "read must keep the requested layout");
        check(f.cells[0] == u'\0' && f.cells[1] == u'\0' && f.cells[2] == u'\0' && f.cells[3] == u'\0',
              "clipped-out cells must stay zero");
        check(f.cells[4] == u'A' && f.cells[5] == u'B', "visible cells must be placed at (x,y) offsets");
    }

    // 2) 右下越界：可见 (2,1)-(3,1)，位于布局第 1 行第 3、4 格。
    {
        fixture f;
        (void)f.buffer.write_text_lines(u"ABCDEFGH", f.state.measurement, f.state.ambiguous_is_wide,
                                        f.state.default_style, true, f.state.scroll_top(), f.state.scroll_bottom(),
                                        true, f.state.default_hyperlink);
        f.read(SMALL_RECT{2, 0, 5, 1});
        check(f.status == 0, "right-bottom clipped read must succeed");
        check(f.returned.Left == 2 && f.returned.Top == 0 && f.returned.Right == 3 && f.returned.Bottom == 1,
              "read must return the clipped region");
        // 4x2 区域：第 1 行第 3、4 格是 'C','D'，第 2 行第 3、4 格是 'G','H'。
        check(f.cells[0] == u'C' && f.cells[1] == u'D', "first row must keep the requested column offset");
        check(f.cells[4] == u'G' && f.cells[5] == u'H', "second row must keep the requested column offset");
    }

    // 3) 反向矩形（Right < Left）：非法参数。
    {
        fixture f;
        f.read(SMALL_RECT{5, 0, 2, 0});
        check(f.status == corehost::coreio::error::status_invalid_parameter, "inverted region must be rejected");
        check(f.returned.Left == 0 && f.returned.Top == 0 && f.returned.Right == 0 && f.returned.Bottom == 0,
              "inverted region must clear the region");
    }

    // 4) 完全在缓冲区外：成功、空区域、全 0。
    {
        fixture f;
        f.read(SMALL_RECT{10, 10, 12, 11});
        check(f.status == 0, "out-of-bounds read must succeed");
        check(f.returned.Left == 0 && f.returned.Top == 0 && f.returned.Right == 0 && f.returned.Bottom == 0,
              "out-of-bounds read must clear the region");
        for (const auto value : f.cells)
        {
            check(value == u'\0', "out-of-bounds read must zero every cell");
        }
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "console read output clip test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("console read output clip test passed\n");
    return EXIT_SUCCESS;
}

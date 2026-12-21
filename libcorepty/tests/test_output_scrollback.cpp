// ED 3（CSI 3 J）必须清掉滚动历史，并让输出侧通知宿主：
//   - 历史的真实数据被释放（不是只清屏）；
//   - scrollback_cleared 随 console_output 发布一次，VT 载体写成 CSI 3 J；
//   - 窗口/静默载体取走后不会重复发布。

#include "terminal_sink.hpp"
#include "test_sink_fixture.hpp"

#include "apply.hpp"
#include "testing/console_kernel.hpp"
#include "console_output.hpp"
#include "vt_parser.hpp"
#include "utility/raw_buffer.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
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

[[nodiscard]] std::string view_of(std::span<const char8_t> bytes)
{
    return std::string{reinterpret_cast<const char *>(bytes.data()), bytes.size()};
}

// 写一行再滚上去，制造真实的滚动历史。
void push_history_line(corehost::console::console_kernel &kernel, char16_t value)
{
    auto &screen = kernel.screen();
    auto &state = kernel.state();
    const char16_t text[1]{value};
    (void)screen.write_text_lines(std::u16string_view{text, 1}, state.measurement, state.ambiguous_is_wide,
                                  state.default_style, state.auto_wrap(), state.scroll_top(), state.scroll_bottom(),
                                  true, state.default_hyperlink);
    screen.scroll_up(1);
}
} // namespace

int main()
{
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (::CreatePipe(&read_pipe, &write_pipe, nullptr, 0) == FALSE)
    {
        std::fprintf(stderr, "CreatePipe failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{20, 3}, processes, objects, window, payload, input_event.view()};
    corehost::conptyio::terminal_writer writer{win32::handle_view{write_pipe}};

    push_history_line(kernel, u'a');
    push_history_line(kernel, u'b');
    push_history_line(kernel, u'c');
    check(kernel.screen().history_size() != 0, "history must exist before ED 3");

    corehost::utility::raw_u16buffer raw;
    corehost::vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
    const auto result = parser.parse(u"\x1b[3J");
    check(result.id == corehost::vtparser::vt_message_id::erase_in_display, "CSI 3 J must parse as ED");
    corehost::vtstate::state_applier applier;
    check(corehost::vtstate::apply(result.id, result.message, kernel.screen(), kernel.state(), applier),
          "ED 3 must be applied");
    check(kernel.screen().history_size() == 0, "ED 3 must release the scrollback history");
    check(kernel.state().output.scrollback_cleared, "ED 3 must flag the scrollback as cleared");

    {
        corehost::conptyio::test_terminal_sink sink{writer, kernel};

        auto frame = kernel.take_output();
        check(frame.scrollback_cleared, "take_output must carry the scrollback flag");
        check(corehost::console::output_changed(frame), "scrollback-only change must be publishable");

        const auto emitted = view_of(sink.compose(frame));
        check(emitted.find("\x1b[3J") != std::string::npos, "VT carrier must emit CSI 3 J");

        auto idle = kernel.take_output();
        check(!idle.scrollback_cleared, "scrollback flag must not survive the drain");
        check(view_of(sink.compose(idle)).find("\x1b[3J") == std::string::npos, "CSI 3 J must not repeat");
    }

    ::CloseHandle(write_pipe);
    ::CloseHandle(read_pipe);

    if (failures != 0)
    {
        std::fprintf(stderr, "output scrollback test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("output scrollback test passed\n");
    return EXIT_SUCCESS;
}

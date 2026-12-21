// XTWINOPS CSI 1 t / CSI 2 t 必须经过 parser + vtstate，再由 VT 载体输出。
#include "terminal_sink.hpp"
#include "test_sink_fixture.hpp"

#include "testing/console_kernel.hpp"
#include "console_output.hpp"
#include "vt_parser.hpp"
#include "apply.hpp"
#include "utility/raw_buffer.hpp"

#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>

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
        corehost::interop::cell_extent{20, 5}, processes, objects, window, payload, input_event.view()};
    corehost::conptyio::terminal_writer writer{win32::handle_view{write_pipe}};
    corehost::conptyio::test_terminal_sink sink{writer, kernel};

    corehost::utility::raw_u16buffer raw;
    corehost::vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
    corehost::vtstate::state_applier applier;

    check(kernel.state().window_visible, "console window starts visible");

    auto result = parser.parse(u"\x1b[2t");
    check(result.id == corehost::vtparser::vt_message_id::window_visibility &&
              !result.message.payload.visibility.visible,
          "CSI 2 t must parse as hidden window visibility");
    (void)corehost::vtstate::apply(result.id, result.message, kernel.screen(), kernel.state(), applier);
    auto frame = kernel.take_output();
    check(frame.window_visibility_changed, "window hide must mark output visibility changed");
    check(corehost::console::output_changed(frame), "window visibility-only frame must be publishable");
    check(!kernel.state().window_visible, "window hide must update console state");
    check(view_of(sink.compose(frame)).find("\x1b[2t") != std::string::npos,
          "VT carrier must emit CSI 2 t for window hide");

    auto idle = kernel.take_output();
    check(!idle.window_visibility_changed, "window hide flag must be consumed once");
    check(view_of(sink.compose(idle)).find("\x1b[2t") == std::string::npos, "CSI 2 t must not be emitted twice");

    parser.reset();
    result = parser.parse(u"\x1b[1t");
    check(result.id == corehost::vtparser::vt_message_id::window_visibility &&
              result.message.payload.visibility.visible,
          "CSI 1 t must parse as visible window visibility");
    (void)corehost::vtstate::apply(result.id, result.message, kernel.screen(), kernel.state(), applier);
    auto shown_frame = kernel.take_output();
    check(shown_frame.window_visibility_changed, "window show must mark output visibility changed");
    check(kernel.state().window_visible, "window show must update console state");
    check(view_of(sink.compose(shown_frame)).find("\x1b[1t") != std::string::npos,
          "VT carrier must emit CSI 1 t for window show");

    ::CloseHandle(write_pipe);
    ::CloseHandle(read_pipe);

    if (failures != 0)
    {
        std::fprintf(stderr, "output window visibility test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("output window visibility test passed\n");
    return EXIT_SUCCESS;
}

// Query delivery is common code; only the compile-time Surface decides whether
// the response is written to the application input queue or dropped in favour
// of the terminal's own response.

#include "conpty_console_surface.hpp"
#include "libconsole/console_surface.hpp"

#include "libconsolestate/console_state.hpp"
#include "libscreen/screen_buffer.hpp"
#include "libvtparser/vt_parser.hpp"
#include "utility/raw_buffer.hpp"

#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <utility>
#include <vector>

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

struct recording_input
{
    std::vector<corehost::consoleinput::input_event> events;

    void push(corehost::consoleinput::input_event event)
    {
        events.push_back(std::move(event));
    }
};

struct drop_surface
{
    static constexpr bool owns_terminal_queries = false;

    template <typename InputChannel>
    void deliver_terminal_query(corehost::utility::raw_u16string &&, InputChannel &) noexcept
    {
        std::abort();
    }
};

} // namespace

int main()
{
    using corehost::vtparser::vt_message_id;

    corehost::utility::raw_u16buffer raw;
    corehost::vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
    corehost::screen::screen_buffer buffer{corehost::interop::cell_extent{10, 5}};
    corehost::console::console_state state{10, 5};
    corehost::console::host_console_surface host;
    static_assert(!corehost::conpty::conpty_console_surface::owns_terminal_queries,
                  "ConPTY must leave query responses to the terminal");

    buffer.set_cursor_position(2, 1);

    const auto query = [&](auto &surface, std::u16string_view sequence, recording_input &input) {
        parser.reset();
        const auto result = parser.parse(sequence);
        const auto handled = corehost::console::handle_terminal_query(surface, result, state, buffer, input);
        parser.reset();
        return handled;
    };

    recording_input host_input;
    check(query(host, u"\x1b[6n", host_input), "host must answer CPR");
    check(host_input.events.size() == 1 &&
              host_input.events[0].type() == corehost::consoleinput::input_event_type::text &&
              host_input.events[0].text() == u"\x1b[2;3R",
          "host CPR response");

    host_input.events.clear();
    check(query(host, u"\x1b[c", host_input), "host must answer DA");
    check(host_input.events.size() == 1 && host_input.events[0].text() == u"\x1b[?1;2c", "host DA response");

    host_input.events.clear();
    check(query(host, u"\x1b[>c", host_input), "host must answer DA2");
    check(host_input.events.size() == 1 && host_input.events[0].text() == u"\x1b[>0;10;1c", "host DA2 response");

    host_input.events.clear();
    check(query(host, u"\x1b[=c", host_input), "host must answer DA3");
    check(host_input.events.size() == 1 && host_input.events[0].text() == u"\x1bP!|00000000\x1b\\",
          "host DA3 response");

    host_input.events.clear();
    check(query(host, u"\x1b[5n", host_input), "host must answer DSR operating status");
    check(host_input.events.size() == 1 && host_input.events[0].text() == u"\x1b[0n", "host operating status response");

    host_input.events.clear();
    check(query(host, u"\x1b[?6n", host_input), "host must answer extended CPR");
    check(host_input.events.size() == 1 && host_input.events[0].text() == u"\x1b[?2;3;1R",
          "host extended CPR response");

    host_input.events.clear();
    check(query(host, u"\x1bP$qm\x1b\\", host_input), "host must answer DECRQSS");
    check(host_input.events.size() == 1 && host_input.events[0].text() == u"\x1bP1$r0m\x1b\\", "host DECRQSS response");

    host_input.events.clear();
    check(query(host, u"\x1b]4;1;?\x07", host_input), "host must answer OSC 4 query");
    check(host_input.events.size() == 1 && host_input.events[0].text() == u"\x1b]4;1;rgb:c5c5/0f0f/1f1f\x1b\\",
          "host OSC 4 response");

    host_input.events.clear();
    check(query(host, u"\x1b]10;?\x07", host_input), "host must answer OSC 10 query");
    check(host_input.events.size() == 1 && host_input.events[0].text() == u"\x1b]10;rgb:cccc/cccc/cccc\x1b\\",
          "host OSC 10 response");

    host_input.events.clear();
    check(query(host, u"\x1b]52;c;?\x07", host_input), "host must defer OSC 52 read query");
    check(host_input.events.empty() && state.output.clipboard_read, "host OSC 52 read query notification");
    (void)state.output.take_clipboard_read();

    host_input.events.clear();
    check(query(host, u"\x1b[?1000$p", host_input), "host must answer DECRQM");
    check(host_input.events.size() == 1 && host_input.events[0].text() == u"\x1b[?1000;2$y", "host DECRPM response");

    recording_input drop_input;
    drop_surface drop;
    check(query(drop, u"\x1b[6n", drop_input), "non-answering surface classifies CPR");
    check(query(drop, u"\x1b[?6n", drop_input), "non-answering surface classifies extended CPR");
    check(query(drop, u"\x1b[5n", drop_input), "non-answering surface classifies DSR");
    check(query(drop, u"\x1b[>c", drop_input), "non-answering surface classifies DA2");
    check(query(drop, u"\x1b[=c", drop_input), "non-answering surface classifies DA3");
    check(query(drop, u"\x1b[?1000$p", drop_input), "non-answering surface classifies DECRQM");
    check(drop_input.events.empty(), "non-answering surface never builds or delivers a response");

    if (failures != 0)
    {
        std::fprintf(stderr, "query surface test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("query surface test passed\n");
    return EXIT_SUCCESS;
}

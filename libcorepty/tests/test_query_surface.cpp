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
    corehost::vtparser::vt_parser parser{raw};
    corehost::screen::screen_buffer buffer{corehost::interop::cell_extent{10, 5}};
    corehost::console::console_state state{10, 5};
    corehost::console::host_console_surface host;
    corehost::conpty::conpty_console_surface conpty;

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
    check(host_input.events.size() == 1 && host_input.events[0].type() == corehost::consoleinput::input_event_type::text &&
              host_input.events[0].text() == u"\x1b[2;3R",
          "host CPR response");

    host_input.events.clear();
    check(query(host, u"\x1b[c", host_input), "host must answer DA");
    check(host_input.events.size() == 1 && host_input.events[0].text() == u"\x1b[?1;2c", "host DA response");

    host_input.events.clear();
    check(query(host, u"\x1b[?1000$p", host_input), "host must answer DECRQM");
    check(host_input.events.size() == 1 && host_input.events[0].text() == u"\x1b[?1000;2$y",
          "host DECRPM response");

    recording_input conpty_input;
    check(query(conpty, u"\x1b[6n", conpty_input), "ConPTY must classify CPR as a terminal query");
    check(query(conpty, u"\x1b[?1000$p", conpty_input), "ConPTY must classify DECRQM as a terminal query");
    check(conpty_input.events.empty(), "ConPTY must not deliver local query responses");

    drop_surface drop;
    recording_input drop_input;
    check(query(drop, u"\x1b[6n", drop_input), "non-answering surface classifies CPR");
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

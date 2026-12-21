// ANSI SM/RM and DECRQM mode handling for IRM and LNM.
#include "apply.hpp"
#include "terminal_response.hpp"
#include "vtstate.hpp"

#include "libconsolestate/console_state.hpp"
#include "libscreen/screen_buffer.hpp"
#include "libvtparser/vt_parser.hpp"
#include "utility/raw_buffer.hpp"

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

} // namespace

int main()
{
    namespace vtparser = corehost::vtparser;
    namespace interop = corehost::interop;

    corehost::utility::raw_u16buffer raw;
    vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
    corehost::screen::screen_buffer buffer{interop::cell_extent{10, 5}};
    corehost::console::console_state state{10, 5};
    corehost::vtstate::state_applier applier;

    const auto parse = [&](std::u16string_view sequence) {
        parser.reset();
        return parser.parse(sequence);
    };
    const auto query = [&](std::u16string_view sequence, std::u16string_view expected, const char *what) {
        const auto result = parse(sequence);
        check(result.id == vtparser::vt_message_id::ansi_mode, what);
        corehost::utility::raw_u16string response;
        check(corehost::vtstate::append_terminal_response(result.id, result.message, state, buffer, response), what);
        check(response == expected, what);
    };

    auto result = parse(u"\x1b[4h");
    check(result.id == vtparser::vt_message_id::ansi_mode, "ANSI IRM set parse");
    check(result.message.payload.ansi_mode.modes.size() == 1 && result.message.payload.ansi_mode.modes[0] == 4 &&
              result.message.payload.ansi_mode.enabled,
          "ANSI IRM set payload");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "ANSI IRM set apply");
    check(state.insert_mode, "ANSI IRM set state");
    query(u"\x1b[4$p", u"\x1b[4;1$y", "ANSI IRM enabled query");

    result = parse(u"\x1b[4l");
    check(result.id == vtparser::vt_message_id::ansi_mode && !result.message.payload.ansi_mode.enabled,
          "ANSI IRM reset parse");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "ANSI IRM reset apply");
    query(u"\x1b[4$p", u"\x1b[4;2$y", "ANSI IRM disabled query");

    query(u"\x1b[20$p", u"\x1b[20;1$y", "ANSI LNM default query");
    result = parse(u"\x1b[20l");
    check(result.id == vtparser::vt_message_id::ansi_mode, "ANSI LNM reset parse");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "ANSI LNM reset apply");
    check(!state.line_feed_new_line(), "ANSI LNM reset state");
    query(u"\x1b[20$p", u"\x1b[20;2$y", "ANSI LNM disabled query");
    result = parse(u"\x1b[20h");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "ANSI LNM set apply");
    check(state.line_feed_new_line(), "ANSI LNM set state");
    query(u"\x1b[20$p", u"\x1b[20;1$y", "ANSI LNM enabled query");

    query(u"\x1b[99$p", u"\x1b[99;0$y", "ANSI unsupported mode query");

    if (failures != 0)
    {
        std::fprintf(stderr, "ANSI mode test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("ANSI mode test passed\n");
    return EXIT_SUCCESS;
}

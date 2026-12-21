// Kitty keyboard protocol flag stack and query for the supported flag 1.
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

    const auto apply = [&](std::u16string_view sequence, vtparser::vt_message_id expected) {
        parser.reset();
        const auto result = parser.parse(sequence);
        check(result.id == expected, "Kitty keyboard parse");
        check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "Kitty keyboard apply");
        parser.reset();
    };
    const auto query = [&]() {
        parser.reset();
        const auto result = parser.parse(u"\x1b[?u");
        check(result.id == vtparser::vt_message_id::kitty_keyboard, "Kitty keyboard query parse");
        corehost::utility::raw_u16string response;
        check(corehost::vtstate::append_terminal_response(result.id, result.message, state, buffer, response),
              "Kitty keyboard query answer");
        parser.reset();
        return response;
    };

    check(query() == u"\x1b[?0u", "Kitty keyboard default flags");
    apply(u"\x1b[=1;1u", vtparser::vt_message_id::kitty_keyboard);
    check(query() == u"\x1b[?1u", "Kitty keyboard replace flags");
    apply(u"\x1b[=0;1u", vtparser::vt_message_id::kitty_keyboard);
    check(query() == u"\x1b[?0u", "Kitty keyboard clear flags");
    apply(u"\x1b[=1;1u", vtparser::vt_message_id::kitty_keyboard);
    apply(u"\x1b[>0u", vtparser::vt_message_id::kitty_keyboard);
    check(query() == u"\x1b[?0u", "Kitty keyboard push");
    apply(u"\x1b[<1u", vtparser::vt_message_id::kitty_keyboard);
    check(query() == u"\x1b[?1u", "Kitty keyboard pop");
    apply(u"\x1b[=1;2u", vtparser::vt_message_id::kitty_keyboard);
    check(query() == u"\x1b[?1u", "Kitty keyboard set mode");
    apply(u"\x1b[=1;3u", vtparser::vt_message_id::kitty_keyboard);
    check(query() == u"\x1b[?0u", "Kitty keyboard reset mode");

    parser.reset();
    const auto unsupported = parser.parse(u"\x1b[=2;1u");
    check(unsupported.id == vtparser::vt_message_id::kitty_keyboard, "Kitty keyboard unsupported flags parsed");
    check(corehost::vtstate::apply(unsupported.id, unsupported.message, buffer, state, applier),
          "Kitty keyboard unsupported flags apply");
    check(query() == u"\x1b[?0u", "Unsupported Kitty flags are not enabled");

    if (failures != 0)
    {
        std::fprintf(stderr, "Kitty keyboard test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("Kitty keyboard test passed\n");
    return EXIT_SUCCESS;
}

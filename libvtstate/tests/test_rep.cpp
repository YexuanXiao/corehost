// REP (CSI Ps b) repeats the last printed character.
#include "apply.hpp"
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
    corehost::vtstate::state_applier applier;

    corehost::screen::screen_buffer buffer{interop::cell_extent{4, 2}};
    corehost::console::console_state state{4, 2};

    const auto apply = [&](std::u16string_view sequence, vtparser::vt_message_id expected) {
        parser.reset();
        const auto result = parser.parse(sequence);
        check(result.id == expected, "REP parse id");
        check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "REP apply");
        parser.reset();
    };

    apply(u"A", vtparser::vt_message_id::text);
    apply(u"\x1b[3b", vtparser::vt_message_id::repeat_character);
    check(buffer.at(0, 0).primary() == u'A' && buffer.at(1, 0).primary() == u'A' && buffer.at(2, 0).primary() == u'A' &&
              buffer.at(3, 0).primary() == u'A',
          "REP writes the previous character");

    apply(u"\x1b[!p", vtparser::vt_message_id::reset);
    apply(u"\x1b[2b", vtparser::vt_message_id::repeat_character);
    check(state.has_previous_character == false, "soft reset clears previous character");

    if (failures != 0)
    {
        std::fprintf(stderr, "REP test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("REP test passed\n");
    return EXIT_SUCCESS;
}

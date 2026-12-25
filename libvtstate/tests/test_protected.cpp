// DECSCA character protection and DECSED/DECSEL selective erase.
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
    namespace screen = corehost::screen;

    corehost::utility::raw_u16buffer raw;
    vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
    corehost::screen::screen_buffer buffer{interop::cell_extent{4, 1}};
    corehost::console::console_state state{4, 1};
    corehost::vtstate::state_applier applier;

    const auto apply = [&](std::u16string_view sequence) {
        parser.reset();
        const auto result = parser.parse(sequence);
        check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "protected sequence apply");
        parser.reset();
    };
    const auto protected_at = [&](std::size_t x) {
        return screen::cell_flags_ops::is_protected(buffer.at(x, 0).flags());
    };

    apply(u"\x1b[1\"q");
    check(state.character_protected, "DECSCA protected state");
    apply(u"AB");
    check(protected_at(0) && protected_at(1), "protected cells");
    apply(u"\x1b[0\"q");
    apply(u"CD");
    check(!protected_at(2) && !protected_at(3), "unprotected cells");

    apply(u"\x1b[?2K");
    check(protected_at(0) && protected_at(1) && buffer.at(0, 0).primary() == u'A' && buffer.at(1, 0).primary() == u'B',
          "DECSEL keeps protected cells");
    check(buffer.at(2, 0).text_unit() == u' ' && buffer.at(3, 0).text_unit() == u' ',
          "DECSEL erases unprotected cells");

    apply(u"\x1b[2K");
    check(buffer.at(0, 0).text_unit() == u' ' && buffer.at(1, 0).text_unit() == u' ',
          "normal EL erases protected cells");

    if (failures != 0)
    {
        std::fprintf(stderr, "protected attribute test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("protected attribute test passed\n");
    return EXIT_SUCCESS;
}

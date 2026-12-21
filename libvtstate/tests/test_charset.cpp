// G0-G3 charset designation, SO/SI, and GL locking shifts.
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
    parser.set_charset_shifts(true);
    corehost::screen::screen_buffer buffer{interop::cell_extent{10, 5}};
    corehost::console::console_state state{10, 5};
    corehost::vtstate::state_applier applier;

    const auto apply = [&](std::u16string_view sequence) {
        parser.reset();
        const auto result = parser.parse(sequence);
        check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "charset sequence apply");
        parser.reset();
    };

    parser.reset();
    auto result = parser.parse(u"\x1b(0");
    check(result.id == vtparser::vt_message_id::designate_charset, "G0 designation parse");
    check(result.message.payload.charset.slot == 0 &&
              result.message.payload.charset.kind == vtparser::vt_charset_kind::dec_line_drawing,
          "G0 designation payload");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "G0 designation apply");
    check(state.line_drawing_charset, "G0 designation active");

    apply(u"\x1b(B");
    check(!state.line_drawing_charset, "G0 ASCII designation");

    parser.reset();
    result = parser.parse(u"\x1b)0");
    check(result.id == vtparser::vt_message_id::designate_charset && result.message.payload.charset.slot == 1,
          "G1 designation");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "G1 designation apply");

    apply(u"\x0e");
    check(state.line_drawing_charset, "SO selects G1");
    apply(u"\x0f");
    check(!state.line_drawing_charset, "SI selects G0");

    apply(u"\x1b*0");
    apply(u"\x1bn");
    check(state.line_drawing_charset, "LS2 selects G2");
    apply(u"\x1b+0");
    apply(u"\x1bo");
    check(state.line_drawing_charset, "LS3 selects G3");
    apply(u"\x1b(B");
    apply(u"\x0f");
    check(!state.line_drawing_charset, "G0 remains available after G2/G3 shifts");

    parser.reset();
    result = parser.parse(u"\x1b)A");
    check(result.id == vtparser::vt_message_id::unknown_sequence, "unsupported charset designation");
    parser.reset();

    parser.reset();
    result = parser.parse(u"\x1bN");
    check(result.id == vtparser::vt_message_id::charset_shift && result.message.payload.charset_shift.single,
          "SS2 parsed");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "SS2 apply");
    parser.reset();

    if (failures != 0)
    {
        std::fprintf(stderr, "charset test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("charset test passed\n");
    return EXIT_SUCCESS;
}

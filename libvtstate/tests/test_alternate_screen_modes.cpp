// Modes 47, 1047 and 1048 are corehost extensions with xterm semantics:
// 47 switches the alternate screen without save or clear, 1047 clears the
// alternate screen on exit, and 1048 is DECSC/DECRC.

#include "apply.hpp"
#include "vtstate.hpp"

#include "libconsolestate/console_state.hpp"
#include "libscreen/screen_buffer.hpp"
#include "libvtparser/vt_parser.hpp"
#include "utility/raw_buffer.hpp"

#include <cstdio>
#include <cstdlib>
#include <string_view>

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
    namespace screen = corehost::screen;
    namespace vtparser = corehost::vtparser;

    {
        corehost::utility::raw_u16buffer raw;
        vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
        screen::screen_buffer buffer{corehost::interop::cell_extent{4, 3}};
        corehost::console::console_state state{4, 3};
        corehost::vtstate::state_applier applier;

        const auto apply_sequence = [&](std::u16string_view sequence) {
            parser.reset();
            const auto result = parser.parse(sequence);
            return corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
        };

        check(buffer.write_scalar(0, 0, u'M', screen::default_cell_style), "main content write");
        buffer.set_cursor_position(1, 0);
        check(apply_sequence(u"\x1b[?47h"), "mode 47 enter must apply");
        check(buffer.alternate_active(), "mode 47 must enter the alternate screen");
        check(buffer.cursor_x() == 1 && buffer.cursor_y() == 0, "mode 47 entry must not change the cursor");
        check(apply_sequence(u"A"), "alternate text write");
        check(buffer.at(1, 0).primary() == u'A', "alternate text must be visible");
        buffer.set_cursor_position(2, 1);
        check(apply_sequence(u"\x1b[?47l"), "mode 47 exit must apply");
        check(!buffer.alternate_active(), "mode 47 must leave the alternate screen");
        check(buffer.cursor_x() == 2 && buffer.cursor_y() == 1, "mode 47 exit must not restore the cursor");
        check(buffer.at(0, 0).primary() == u'M', "mode 47 must preserve main screen content");
        check(apply_sequence(u"\x1b[?47h"), "mode 47 re-enter must apply");
        check(buffer.at(1, 0).primary() == u'A', "mode 47 must not clear the alternate screen");
    }

    {
        corehost::utility::raw_u16buffer raw;
        vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
        screen::screen_buffer buffer{corehost::interop::cell_extent{4, 3}};
        corehost::console::console_state state{4, 3};
        corehost::vtstate::state_applier applier;

        const auto apply_sequence = [&](std::u16string_view sequence) {
            parser.reset();
            const auto result = parser.parse(sequence);
            return corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
        };

        check(apply_sequence(u"\x1b[?47h"), "mode 47 pre-fill enter must apply");
        check(apply_sequence(u"C"), "alternate pre-fill write");
        check(apply_sequence(u"\x1b[?47l"), "mode 47 pre-fill exit must apply");
        check(apply_sequence(u"\x1b[?1047h"), "mode 1047 enter must apply");
        check(buffer.alternate_active(), "mode 1047 must enter the alternate screen");
        check(buffer.at(0, 0).primary() == u'C', "mode 1047 entry must not clear the alternate screen");
        buffer.set_cursor_position(1, 1);
        check(apply_sequence(u"D"), "mode 1047 alternate write");
        buffer.set_cursor_position(2, 2);
        check(apply_sequence(u"\x1b[?1047l"), "mode 1047 exit must apply");
        check(!buffer.alternate_active(), "mode 1047 must leave the alternate screen");
        check(buffer.cursor_x() == 2 && buffer.cursor_y() == 2, "mode 1047 exit must not restore the cursor");
        check(apply_sequence(u"\x1b[?1047h"), "mode 1047 re-enter must apply");
        check(buffer.at(0, 0).text_unit() == u' ' && buffer.at(1, 1).text_unit() == u' ',
              "mode 1047 must clear the alternate screen on exit");
    }

    {
        corehost::utility::raw_u16buffer raw;
        vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
        screen::screen_buffer buffer{corehost::interop::cell_extent{4, 3}};
        corehost::console::console_state state{4, 3};
        corehost::vtstate::state_applier applier;

        const auto apply_sequence = [&](std::u16string_view sequence) {
            parser.reset();
            const auto result = parser.parse(sequence);
            return corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
        };

        const auto saved_style = static_cast<screen::cell_style>(1);
        state.default_style = saved_style;
        buffer.set_cursor_position(1, 2);
        check(apply_sequence(u"\x1b[?1048h"), "mode 1048 save must apply");
        buffer.set_cursor_position(3, 0);
        state.default_style = screen::default_cell_style;
        check(apply_sequence(u"\x1b[?1048l"), "mode 1048 restore must apply");
        check(buffer.cursor_x() == 1 && buffer.cursor_y() == 2, "mode 1048 must restore the cursor");
        check(state.default_style == saved_style, "mode 1048 must restore the default style");
        check(!buffer.alternate_active(), "mode 1048 must not switch screen buffers");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "alternate screen mode test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("alternate screen mode test passed\n");
    return EXIT_SUCCESS;
}

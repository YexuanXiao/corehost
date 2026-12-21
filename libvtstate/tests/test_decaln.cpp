// DECALN (ESC # 8) parser and screen/console-state behavior.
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
    screen::screen_buffer buffer{interop::cell_extent{10, 5}};
    corehost::console::console_state state{10, 5};
    corehost::vtstate::state_applier applier;

    buffer.fill_chars(interop::make_cell_rect(0, 0, buffer.width(), buffer.height()), u'X');
    state.set_private_mode(corehost::console::private_mode::origin, true);
    state.set_private_mode(corehost::console::private_mode::allow_declrmm, true);
    state.set_scroll_region(interop::to_row_count(1), interop::to_row_count(3), buffer.height());
    state.set_horizontal_margins(interop::to_column_count(2), interop::to_column_count(7));

    parser.reset();
    const auto rendition = parser.parse(u"\x1b#6");
    check(rendition.id == vtparser::vt_message_id::set_line_rendition, "line rendition parses");
    check(corehost::vtstate::apply(rendition.id, rendition.message, buffer, state, applier), "line rendition applies");
    check(buffer.is_double_width(buffer.cursor_y()), "double-width flag set before DECALN");
    parser.reset();

    const auto decaln = parser.parse(u"\x1b#8");
    check(decaln.id == vtparser::vt_message_id::screen_alignment_pattern, "DECALN parses");
    check(corehost::vtstate::apply(decaln.id, decaln.message, buffer, state, applier), "DECALN applies");
    parser.reset();

    for (std::size_t y = 0; y < buffer.height(); ++y)
    {
        for (std::size_t x = 0; x < buffer.width(); ++x)
        {
            if (buffer.at(x, y).primary() != u'E')
            {
                check(false, "DECALN must fill every cell with E");
                y = buffer.height();
                break;
            }
        }
    }
    check(buffer.cursor_x() == 0 && buffer.cursor_y() == 0, "DECALN homes the cursor");
    check(!state.private_mode_enabled(corehost::console::private_mode::origin), "DECALN clears origin mode");
    check(!state.private_mode_enabled(corehost::console::private_mode::allow_declrmm),
          "DECALN clears horizontal-margin permission");
    check(state.scroll_top() == 0 && state.scroll_bottom() == static_cast<interop::row_count>(buffer.height() - 1),
          "DECALN restores vertical margins");
    check(state.scroll_left() == 0 && state.scroll_right() == static_cast<interop::column_count>(buffer.width() - 1),
          "DECALN restores horizontal margins");
    check(!buffer.is_double_width(0), "DECALN clears line rendition");

    if (failures != 0)
    {
        std::fprintf(stderr, "DECALN test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("DECALN test passed\n");
    return EXIT_SUCCESS;
}

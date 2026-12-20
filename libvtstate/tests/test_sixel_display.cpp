// DECSDM (mode 80): Sixel display mode changes the placement origin, available
// page extent and scrolling behavior. Kitty graphics and ordinary text are
// unaffected.

#include "apply.hpp"
#include "vt_parser.hpp"
#include "vtstate.hpp"

#include "libconsolestate/console_state.hpp"
#include "libscreen/screen_buffer.hpp"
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

constexpr std::u16string_view sixel = u"\x1bP0;0;0q\"1;1;16;64#0;2;100;100;100#0!2~\x1b\\";

} // namespace

int main()
{
    using corehost::console::private_mode;

    {
        corehost::screen::screen_buffer buffer{corehost::interop::cell_extent{4, 3}};
        corehost::console::console_state state{4, 3};
        corehost::vtstate::state_applier applier;
        buffer.set_cursor_position(2, 2);
        (void)buffer.write_scalar(3, 0, u'A', state.default_style);
        (void)state.set_private_mode(private_mode::sixel_display, true);
        check(applier.apply_image(sixel, buffer, state), "display-mode Sixel must apply");
        check(buffer.at(0, 0).has_image() && buffer.at(1, 2).has_image(),
              "display-mode Sixel starts at page origin and clamps at page bottom");
        check(!buffer.at(2, 0).has_image(), "display-mode Sixel must be right-clamped");
        check(buffer.at(3, 0).primary() == u'A', "display-mode Sixel must not scroll text");
        check(buffer.cursor_x() == 2 && buffer.cursor_y() == 2,
              "display-mode Sixel must leave the text cursor unchanged");
    }

    {
        corehost::screen::screen_buffer buffer{corehost::interop::cell_extent{4, 3}};
        corehost::console::console_state state{4, 3};
        corehost::vtstate::state_applier applier;
        buffer.set_cursor_position(1, 2);
        check(applier.apply_image(sixel, buffer, state), "normal Sixel must apply");
        check(buffer.at(1, 0).has_image() && buffer.at(2, 2).has_image(),
              "normal Sixel starts at the cursor and scrolls into the margin");
        check(!buffer.at(0, 0).has_image(), "normal Sixel must keep its horizontal origin");
        check(buffer.cursor_x() == 1 && buffer.cursor_y() == 2,
              "normal Sixel cursor uses the original column and final image row");
    }

    {
        corehost::screen::screen_buffer buffer{corehost::interop::cell_extent{8, 3}};
        corehost::console::console_state state{8, 3};
        corehost::vtstate::state_applier applier;
        state.set_horizontal_margins(1, 4);
        buffer.set_cursor_position(2, 0);
        check(applier.apply_image(sixel, buffer, state), "margin-clipped Sixel must apply");
        check(buffer.at(2, 0).has_image() && buffer.at(3, 2).has_image(),
              "normal Sixel is clipped to the horizontal margins");
        check(!buffer.at(1, 0).has_image() && !buffer.at(4, 0).has_image(),
              "normal Sixel does not draw outside the horizontal margins");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "Sixel display test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("Sixel display test passed\n");
    return EXIT_SUCCESS;
}

// DECIC/DECDC column insertion/deletion within the scrolling margins.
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
    screen::screen_buffer buffer{interop::cell_extent{8, 4}};
    corehost::console::console_state state{8, 4};
    corehost::vtstate::state_applier applier;

    for (std::size_t y = 0; y < buffer.height(); ++y)
    {
        buffer.fill_chars(interop::make_cell_rect(0, y, buffer.width(), 1), static_cast<char16_t>(u'A' + y));
    }
    state.set_scroll_region(interop::to_row_count(1), interop::to_row_count(2), buffer.height());
    state.set_horizontal_margins(interop::to_column_count(2), interop::to_column_count(6));
    buffer.set_cursor_position(3, 1);

    const auto apply = [&](std::u16string_view sequence) {
        parser.reset();
        const auto result = parser.parse(sequence);
        check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "column edit applies");
        parser.reset();
    };

    apply(u"\x1b[2'}");
    check(buffer.at(3, 1).text_unit() == u' ' && buffer.at(4, 1).text_unit() == u' ',
          "DECIC clears the inserted columns");
    check(buffer.at(5, 1).primary() == u'B' && buffer.at(6, 1).primary() == u'B',
          "DECIC shifts the right side of row 1");
    check(buffer.at(5, 2).primary() == u'C' && buffer.at(6, 2).primary() == u'C',
          "DECIC shifts the right side of row 2");
    check(buffer.at(0, 0).primary() == u'A' && buffer.at(3, 0).primary() == u'A',
          "DECIC leaves rows outside the vertical margins unchanged");
    check(buffer.cursor_x() == 3 && buffer.cursor_y() == 1, "DECIC keeps the cursor position");

    apply(u"\x1b[2'~");
    check(buffer.at(3, 1).primary() == u'B' && buffer.at(4, 1).primary() == u'B',
          "DECDC restores the right-side content");
    check(buffer.at(5, 1).text_unit() == u' ' && buffer.at(6, 1).text_unit() == u' ',
          "DECDC clears the trailing columns");
    check(buffer.at(0, 0).primary() == u'A' && buffer.at(3, 0).primary() == u'A',
          "DECDC leaves rows outside the vertical margins unchanged");

    if (failures != 0)
    {
        std::fprintf(stderr, "column edit test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("column edit test passed\n");
    return EXIT_SUCCESS;
}

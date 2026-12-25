// DECLRMM (mode 69), DECSLRM and DECOM (mode 6) with the horizontal margin
// model: margin setting, origin-relative cursor movement, margin-aware edits
// and scrolling, and line rendition reset.

#include "apply.hpp"
#include "vt_parser.hpp"
#include "vtstate.hpp"

#include "libconsolestate/console_state.hpp"
#include "libscreen/screen_buffer.hpp"
#include "utility/raw_buffer.hpp"

#include <cstdint>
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

struct harness
{
    corehost::utility::raw_u16buffer raw;
    corehost::vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
    corehost::screen::screen_buffer buffer;
    corehost::console::console_state state;
    corehost::vtstate::state_applier applier;

    explicit harness(std::uint16_t width = 10, std::uint16_t height = 5)
        : buffer{corehost::interop::cell_extent{width, height}}, state{width, height}
    {
    }

    void apply(std::u16string_view sequence)
    {
        const auto result = parser.parse(sequence);
        if (result.id == corehost::vtparser::vt_message_id::continue_)
        {
            std::fprintf(stderr, "sequence did not complete\n");
            ++failures;
            return;
        }
        if (!corehost::vtstate::apply(result.id, result.message, buffer, state, applier))
        {
            std::fprintf(stderr, "sequence was not applied\n");
            ++failures;
        }
        parser.reset();
    }
};

void write_row(corehost::screen::screen_buffer &buffer, std::size_t y, char16_t value)
{
    for (std::size_t x = 0; x < buffer.width(); ++x)
    {
        (void)buffer.write_scalar(x, y, value, corehost::screen::cell_style{});
    }
}

} // namespace

int main()
{
    using corehost::console::private_mode;
    using corehost::screen::line_flag;

    {
        harness h;
        h.buffer.set_cursor_position(4, 2);
        h.apply(u"\x1b[3;8s");
        check(h.state.scroll_left() == 0 && h.state.scroll_right() == 9,
              "CSI s without DECLRMM saves the cursor and leaves margins full");
        check(h.buffer.cursor_x() == 4 && h.buffer.cursor_y() == 2 && h.state.saved_cursor.valid,
              "CSI s without DECLRMM does not move the cursor");

        h.apply(u"\x1b[?69h");
        h.apply(u"\x1b[3;8s");
        check(h.state.scroll_left() == 2 && h.state.scroll_right() == 7, "DECSLRM sets inclusive margins");
        check(h.buffer.cursor_x() == 0 && h.buffer.cursor_y() == 0, "DECSLRM homes the cursor in absolute mode");

        h.apply(u"\x1b[?6h");
        check(h.buffer.cursor_x() == 2 && h.buffer.cursor_y() == 0, "DECOM homes the cursor to the margin origin");
        h.apply(u"\x1b[2;2H");
        check(h.buffer.cursor_x() == 3 && h.buffer.cursor_y() == 1, "DECOM makes CUP relative to margins");
        h.apply(u"\x1b[20;20H");
        check(h.buffer.cursor_x() == 7 && h.buffer.cursor_y() == 4, "DECOM clamps cursor positions to the margin area");

        h.apply(u"\x1b[?6l");
        check(h.buffer.cursor_x() == 0 && h.buffer.cursor_y() == 0, "DECRST 6 homes the cursor absolutely");
        h.apply(u"\x1b[?69l");
        check(h.state.scroll_left() == 0 && h.state.scroll_right() == 9 &&
                  !h.state.private_mode_enabled(private_mode::allow_declrmm),
              "DECRST 69 resets the horizontal margins");
    }

    {
        harness h;
        h.apply(u"\x1b[?69h");
        h.apply(u"\x1b[3;8s");
        h.buffer.set_cursor_position(5, 3);
        h.apply(u"\x1b[8;3s");
        h.apply(u"\x1b[1;20s");
        check(h.state.scroll_left() == 2 && h.state.scroll_right() == 7 && h.buffer.cursor_x() == 5 &&
                  h.buffer.cursor_y() == 3,
              "invalid DECSLRM parameters leave margins and cursor unchanged");
        h.apply(u"\x1b[1;10s");
        check(h.state.scroll_left() == 0 && h.state.scroll_right() == 9 && h.buffer.cursor_x() == 0 &&
                  h.buffer.cursor_y() == 0,
              "DECSLRM to the full width clears margins and homes the cursor");
    }

    {
        harness h;
        constexpr auto mask = static_cast<corehost::screen::line_flags>(
            corehost::screen::line_flag_ops::raw(line_flag::double_width) |
            corehost::screen::line_flag_ops::raw(line_flag::double_height_top) |
            corehost::screen::line_flag_ops::raw(line_flag::double_height_bottom));
        h.buffer.set_flags(0, corehost::screen::line_flag_ops::raw(line_flag::double_width) |
                                  corehost::screen::line_flag_ops::raw(line_flag::wrap));
        h.buffer.set_flags(1, corehost::screen::line_flag_ops::raw(line_flag::double_height_top));
        h.buffer.set_flags(2, corehost::screen::line_flag_ops::raw(line_flag::double_height_bottom));
        h.apply(u"\x1b[?69h");
        check((h.buffer.flags(0) & mask) == 0 && (h.buffer.flags(1) & mask) == 0 && (h.buffer.flags(2) & mask) == 0,
              "DECSET 69 resets line renditions");
        check((h.buffer.flags(0) & corehost::screen::line_flag_ops::raw(line_flag::wrap)) != 0,
              "DECSET 69 preserves non-rendition line flags");

        h.apply(u"\x1b[2;5s");
        h.buffer.set_flags(1, corehost::screen::line_flag_ops::raw(line_flag::double_height_top));
        h.apply(u"\x1b[!p");
        check(!h.state.private_mode_enabled(private_mode::allow_declrmm) && h.state.scroll_left() == 0 &&
                  h.state.scroll_right() == 9,
              "DECSTR disables DECLRMM and clears horizontal margins");
        check((h.buffer.flags(1) & mask) == 0, "DECSTR resets line renditions");
    }

    {
        harness h;
        h.apply(u"\x1b[?69h");
        h.apply(u"\x1b[3;6s");
        for (std::size_t x = 0; x < 8; ++x)
        {
            (void)h.buffer.write_scalar(x, 0, static_cast<char16_t>(u'a' + x), corehost::screen::cell_style{});
        }
        h.buffer.set_cursor_position(3, 0);
        h.apply(u"\x1b[1@");
        check(h.buffer.at(3, 0).text_unit() == u' ' && h.buffer.at(4, 0).primary() == u'd' &&
                  h.buffer.at(5, 0).primary() == u'e' && h.buffer.at(6, 0).primary() == u'g',
              "ICH shifts only inside the horizontal margins");
        h.apply(u"\x1b[1P");
        check(h.buffer.at(3, 0).primary() == u'd' && h.buffer.at(4, 0).primary() == u'e' &&
                  h.buffer.at(5, 0).text_unit() == u' ' && h.buffer.at(6, 0).primary() == u'g',
              "DCH shifts only inside the horizontal margins");
    }

    {
        harness h{5, 4};
        h.apply(u"\x1b[?69h");
        h.apply(u"\x1b[2;4s");
        write_row(h.buffer, 0, u'A');
        write_row(h.buffer, 1, u'B');
        write_row(h.buffer, 2, u'C');
        h.buffer.set_cursor_position(2, 1);
        h.apply(u"\x1b[L");
        check(h.buffer.at(1, 1).text_unit() == u' ' && h.buffer.at(1, 2).primary() == u'B' &&
                  h.buffer.at(4, 1).primary() == u'B' && h.buffer.at(3, 0).primary() == u'A',
              "IL scrolls only the horizontal margin area and preserves outside cells");
        check(h.buffer.cursor_x() == 1 && h.buffer.cursor_y() == 1, "IL homes the cursor to the left margin");
        h.apply(u"\x1b[M");
        check(h.buffer.at(1, 1).primary() == u'B' && h.buffer.at(1, 2).primary() == u'C' &&
                  h.buffer.at(1, 3).text_unit() == u' ' && h.buffer.at(0, 1).primary() == u'B',
              "DL shifts only inside the horizontal margins");
    }

    {
        harness h{5, 3};
        h.apply(u"\x1b[?69h");
        h.apply(u"\x1b[2;4s");
        write_row(h.buffer, 0, u'A');
        write_row(h.buffer, 1, u'B');
        write_row(h.buffer, 2, u'C');
        h.buffer.set_cursor_position(0, 0);
        h.apply(u"\x1b[1S");
        check(h.buffer.at(1, 0).primary() == u'B' && h.buffer.at(1, 1).primary() == u'C' &&
                  h.buffer.at(1, 2).text_unit() == u' ' && h.buffer.at(0, 0).primary() == u'A' &&
                  h.buffer.at(4, 2).primary() == u'C',
              "SU scrolls only the horizontal margin area");
        h.apply(u"\x1b[1T");
        check(h.buffer.at(1, 0).text_unit() == u' ' && h.buffer.at(1, 1).primary() == u'B' &&
                  h.buffer.at(1, 2).primary() == u'C' && h.buffer.at(0, 2).primary() == u'C',
              "SD scrolls only the horizontal margin area");
    }

    {
        harness h{5, 3};
        h.apply(u"\x1b[?69h");
        h.apply(u"\x1b[2;4s");
        write_row(h.buffer, 0, u'A');
        write_row(h.buffer, 1, u'B');
        write_row(h.buffer, 2, u'C');
        h.buffer.set_cursor_position(2, 2);
        h.apply(u"\n");
        check(h.buffer.at(1, 0).primary() == u'B' && h.buffer.at(1, 1).primary() == u'C' &&
                  h.buffer.at(1, 2).text_unit() == u' ' && h.buffer.at(0, 2).primary() == u'C',
              "line feed scrolls only the horizontal margin area");
        check(h.buffer.cursor_x() == 1 && h.buffer.cursor_y() == 2,
              "line feed returns to the left margin when inside the margins");

        h.buffer.set_cursor_position(2, 0);
        h.apply(u"\x1bM");
        check(h.buffer.at(1, 0).text_unit() == u' ' && h.buffer.at(1, 1).primary() == u'B' &&
                  h.buffer.at(1, 2).primary() == u'C' && h.buffer.at(0, 0).primary() == u'A',
              "reverse index scrolls only the horizontal margin area");
    }

    {
        harness h{8, 3};
        h.apply(u"\x1b[?69h");
        h.apply(u"\x1b[2;5s");
        h.buffer.set_cursor_position(3, 0);
        h.apply(u"abcdefg");
        check(h.buffer.at(3, 0).primary() == u'a' && h.buffer.at(4, 0).primary() == u'b' &&
                  h.buffer.at(1, 1).primary() == u'c' && h.buffer.at(4, 1).primary() == u'f' &&
                  h.buffer.at(1, 2).primary() == u'g',
              "text wraps at the right margin and continues at the left margin");
        check(h.buffer.cursor_x() == 2 && h.buffer.cursor_y() == 2, "margin-wrapped text ends at the expected cursor");
    }

    {
        harness h{6, 4};
        h.apply(u"\x1b[?69h");
        h.apply(u"\x1b[2;3r");
        h.apply(u"\x1b[2;5s");
        h.buffer.set_cursor_position(3, 2);
        h.apply(u"abcd");
        check(h.buffer.at(1, 2).primary() == u'c' && h.buffer.at(2, 2).primary() == u'd',
              "text wraps into the bottom margin and scrolls it");
        check(h.buffer.at(0, 3).text_unit() == u' ' && h.buffer.at(1, 3).text_unit() == u' ',
              "margin-wrapped text does not write below the bottom margin");
        check(h.buffer.cursor_x() == 3 && h.buffer.cursor_y() == 2,
              "margin-wrapped text keeps the cursor inside the scroll region");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "horizontal margin test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("horizontal margin test passed\n");
    return EXIT_SUCCESS;
}

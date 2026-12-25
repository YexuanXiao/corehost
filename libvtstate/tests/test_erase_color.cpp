// DECECM (mode 117): erase operations use either the current colors with
// SGR modifiers/hyperlinks cleared, or the default text attributes/colors.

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

struct harness
{
    corehost::utility::raw_u16buffer raw;
    corehost::vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
    corehost::screen::screen_buffer buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state state{4, 2};
    corehost::vtstate::state_applier applier;

    void apply(std::u16string_view sequence)
    {
        parser.reset();
        const auto result = parser.parse(sequence);
        (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    }
};

} // namespace

int main()
{
    using corehost::console::private_mode;

    harness h;
    h.apply(u"\x1b[1;4;7;31;44m");
    h.apply(u"\x1b]8;;https://example.test/\x07");
    const auto before = h.buffer.styles().at(h.state.default_style);
    check((before.legacy_attributes & 0x4000) != 0 && (before.legacy_attributes & 0x8000) != 0,
          "test style must carry reverse/underline attributes");

    h.apply(u"\x1b[2K");
    const auto &cleared = h.buffer.at(0, 0);
    const auto &cleared_style = h.buffer.styles().at(cleared.style());
    check(cleared.text_unit() == u' ', "ERASE LINE must clear the line");
    check(cleared_style.attributes == 0, "DECECM off must clear SGR modifiers");
    check(cleared_style.foreground == before.foreground && cleared_style.background == before.background,
          "DECECM off must preserve current colors");
    check(cleared_style.underline.kind == corehost::screen::color_kind::default_color,
          "DECECM off must clear underline color");
    check(cleared_style.legacy_attributes == (before.legacy_attributes & 0x00FF),
          "DECECM off must preserve only legacy color bits");
    check(cleared.hyperlink() == corehost::screen::no_cell_hyperlink, "DECECM off must clear hyperlinks");

    (void)h.state.set_private_mode(private_mode::erase_color, true);
    h.apply(u"\x1b[2J");
    const auto &default_cleared = h.buffer.at(0, 0);
    const auto &default_style = h.buffer.styles().at(default_cleared.style());
    check(default_style.attributes == 0, "DECECM on must use default attributes");
    check(default_style.foreground.kind == corehost::screen::color_kind::default_color &&
              default_style.background.kind == corehost::screen::color_kind::default_color,
          "DECECM on must use default colors");
    check(default_style.legacy_attributes == 0x0007, "DECECM on must use legacy default attributes");
    check(default_cleared.hyperlink() == corehost::screen::no_cell_hyperlink, "DECECM on must clear hyperlinks");

    // Blank filling from line insertion follows the same DECECM selection.
    harness scroll;
    scroll.apply(u"\x1b[1;31;44m");
    scroll.apply(u"\x1b]8;;https://example.test/\x07");
    scroll.apply(u"\x1b[2L");
    const auto &scrolled = scroll.buffer.at(0, 0);
    const auto &scrolled_style = scroll.buffer.styles().at(scrolled.style());
    check(scrolled.text_unit() == u' ' && scrolled_style.attributes == 0,
          "insert-line blank fill must clear SGR modifiers");
    check(scrolled_style.foreground.kind == corehost::screen::color_kind::indexed &&
              scrolled_style.background.kind == corehost::screen::color_kind::indexed,
          "insert-line blank fill must preserve current colors");
    check(scrolled.hyperlink() == corehost::screen::no_cell_hyperlink, "insert-line blank fill must clear hyperlinks");

    if (failures != 0)
    {
        std::fprintf(stderr, "erase color test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("erase color test passed\n");
    return EXIT_SUCCESS;
}

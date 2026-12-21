// Terminal-owned palette state and theme override behavior.
#include "libconsolestate/console_state.hpp"
#include "libconfig/config.hpp"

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
    corehost::console::console_state state{10, 5};
    const auto defaults = corehost::console::default_terminal_colors();
    check(state.colors == defaults, "terminal colors start at the default palette");
    check(state.default_colors == defaults, "default palette starts at the default palette");

    const auto light = corehost::console::terminal_colors_from_scheme(corehost::config::one_half_light_scheme());
    state.apply_terminal_theme(light);
    check(state.colors == light, "theme change updates non-overridden colors");
    check(state.default_colors == light, "theme change updates the default snapshot");

    state.set_terminal_palette_entry(1, 0x123456);
    state.set_terminal_foreground(0x654321);
    state.set_terminal_background(0x111111);
    state.set_terminal_cursor(0x222222);
    const auto dark = corehost::console::terminal_colors_from_scheme(corehost::config::campbell_scheme());
    state.apply_terminal_theme(dark);

    check(state.colors.indexed[1] == 0x123456, "OSC palette override survives theme change");
    check(state.colors.foreground == 0x654321, "OSC foreground override survives theme change");
    check(state.colors.background == 0x111111, "OSC background override survives theme change");
    check(state.colors.cursor == 0x222222, "OSC cursor override survives theme change");
    check(state.colors.indexed[0] == dark.indexed[0], "non-overridden palette entry follows theme");
    check(state.default_colors.indexed[1] == dark.indexed[1], "default snapshot follows theme");

    state.reset_terminal_palette_entry(1);
    state.reset_terminal_foreground();
    state.reset_terminal_background();
    state.reset_terminal_cursor();
    check(state.colors.indexed[1] == dark.indexed[1], "palette entry reset uses the current default");
    check(state.colors.foreground == dark.foreground, "foreground reset uses the current default");
    check(state.colors.background == dark.background, "background reset uses the current default");
    check(state.colors.cursor == dark.cursor, "cursor reset uses the current default");

    state.set_terminal_palette_entry(2, 0xABCDEF);
    state.reset_terminal_palette();
    check(state.colors.indexed[2] == dark.indexed[2], "palette reset uses the current default");
    check(state.colors == dark, "palette reset clears all indexed overrides");

    if (failures != 0)
    {
        std::fprintf(stderr, "terminal colors test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("terminal colors test passed\n");
    return EXIT_SUCCESS;
}

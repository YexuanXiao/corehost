// Host VT mouse encoding: tracking mode filtering, X10/UTF-8/SGR encodings,
// modifiers, wheel axes and mode 1007 alternate-scroll conversion.

#include "mouse_input.hpp"

#include "libconsolestate/console_state.hpp"
#include "utility/raw_buffer.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace
{

int failures = 0;

constexpr corehost::console::private_mode tracking_modes[]{
    corehost::console::private_mode::mouse_tracking_button,
    corehost::console::private_mode::mouse_tracking_button_event,
    corehost::console::private_mode::mouse_tracking_any,
    corehost::console::private_mode::mouse_encoding_utf8,
    corehost::console::private_mode::mouse_encoding_sgr,
};

void reset_mouse_modes(corehost::console::console_state &state)
{
    state.reset_private_modes(true);
    for (const auto mode : tracking_modes)
    {
        (void)state.set_private_mode(mode, false);
    }
}

void check_sequence(corehost::console::console_state &state, bool alternate_active,
                    const corehost::console::mouse_input_event &event, std::u16string_view expected, const char *what)
{
    corehost::utility::raw_u16string output;
    const auto handled = corehost::console::try_encode_vt_mouse(state, alternate_active, event, output);
    if (handled != !expected.empty() || !std::equal(output.begin(), output.end(), expected.begin(), expected.end()))
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

} // namespace

int main()
{
    using corehost::console::mouse_action;
    using corehost::console::mouse_button;
    using corehost::console::mouse_input_event;
    using corehost::console::private_mode;

    corehost::console::console_state state{40, 10};

    // SGR 1006 with button tracking (1000).
    reset_mouse_modes(state);
    (void)state.set_private_mode(private_mode::mouse_tracking_button, true);
    (void)state.set_private_mode(private_mode::mouse_encoding_sgr, true);
    check_sequence(state, false, mouse_input_event{.action = mouse_action::press, .x = 4, .y = 2}, u"\x1b[<0;5;3M",
                   "SGR left press");
    check_sequence(state, false,
                   mouse_input_event{.action = mouse_action::release, .x = 4, .y = 2, .button = mouse_button::right},
                   u"\x1b[<2;5;3m", "SGR right release");
    check_sequence(state, false, mouse_input_event{.action = mouse_action::move, .x = 4, .y = 2}, u"",
                   "button tracking rejects move");
    check_sequence(state, false, mouse_input_event{.action = mouse_action::wheel_up, .x = 0, .y = 0}, u"\x1b[<64;1;1M",
                   "SGR wheel up");
    check_sequence(state, false, mouse_input_event{.action = mouse_action::wheel_left, .x = 0, .y = 0},
                   u"\x1b[<66;1;1M", "SGR wheel left");
    check_sequence(state, false, mouse_input_event{.action = mouse_action::wheel_right, .x = 0, .y = 0},
                   u"\x1b[<67;1;1M", "SGR wheel right");
    check_sequence(state, false,
                   mouse_input_event{.action = mouse_action::press,
                                     .x = 1,
                                     .y = 1,
                                     .button = mouse_button::right,
                                     .shift = true,
                                     .alt = true,
                                     .control = true},
                   u"\x1b[<30;2;2M", "SGR modifiers");

    // 1002 moves only while a physical button is down.
    reset_mouse_modes(state);
    (void)state.set_private_mode(private_mode::mouse_tracking_button_event, true);
    (void)state.set_private_mode(private_mode::mouse_encoding_sgr, true);
    check_sequence(state, false,
                   mouse_input_event{.action = mouse_action::move, .x = 1, .y = 2, .pressed_buttons = 0x0001u},
                   u"\x1b[<32;2;3M", "1002 left drag");
    check_sequence(state, false, mouse_input_event{.action = mouse_action::move, .x = 1, .y = 2}, u"",
                   "1002 hover rejected");
    check_sequence(state, false,
                   mouse_input_event{.action = mouse_action::move, .x = 1, .y = 2, .pressed_buttons = 0x0004u},
                   u"\x1b[<33;2;3M", "1002 middle drag");

    // 1003 reports hover.
    reset_mouse_modes(state);
    (void)state.set_private_mode(private_mode::mouse_tracking_any, true);
    (void)state.set_private_mode(private_mode::mouse_encoding_sgr, true);
    check_sequence(state, false, mouse_input_event{.action = mouse_action::move, .x = 3, .y = 4}, u"\x1b[<35;4;5M",
                   "1003 hover");

    // Default X10 encoding.
    reset_mouse_modes(state);
    (void)state.set_private_mode(private_mode::mouse_tracking_button, true);
    check_sequence(state, false, mouse_input_event{.action = mouse_action::press, .x = 0, .y = 0}, u"\x1b[M !!",
                   "X10 left press");
    check_sequence(state, false, mouse_input_event{.action = mouse_action::release, .x = 0, .y = 0}, u"\x1b[M#!!",
                   "X10 left release");
    check_sequence(state, false, mouse_input_event{.action = mouse_action::wheel_left, .x = 0, .y = 0}, u"\x1b[Mb!!",
                   "X10 wheel left");
    check_sequence(state, false, mouse_input_event{.action = mouse_action::press, .x = 95, .y = 0}, u"",
                   "X10 coordinate limit");
    (void)state.set_private_mode(private_mode::mouse_tracking_any, true);
    check_sequence(state, false, mouse_input_event{.action = mouse_action::move, .x = 1, .y = 2}, u"\x1b[MC\"#",
                   "X10 hover");

    // UTF-8 1005 coordinates use the extended range.
    reset_mouse_modes(state);
    (void)state.set_private_mode(private_mode::mouse_tracking_any, true);
    (void)state.set_private_mode(private_mode::mouse_encoding_utf8, true);
    corehost::utility::raw_u16string utf8_expected{u"\x1b[MC"};
    utf8_expected.push_back(static_cast<char16_t>(0x0085));
    utf8_expected.push_back(static_cast<char16_t>(0x0085));
    check_sequence(state, false, mouse_input_event{.action = mouse_action::move, .x = 100, .y = 100},
                   std::u16string_view{utf8_expected.data(), utf8_expected.size()}, "UTF-8 extended hover");
    check_sequence(state, false, mouse_input_event{.action = mouse_action::press, .x = 32735, .y = 0}, u"",
                   "UTF-8 coordinate limit");

    // Mode 1007 alternate scroll.
    reset_mouse_modes(state);
    check_sequence(state, true, mouse_input_event{.action = mouse_action::wheel_up, .x = 0, .y = 0}, u"\x1b[A",
                   "1007 ANSI up");
    (void)state.set_private_mode(private_mode::cursor_keys, true);
    check_sequence(state, true, mouse_input_event{.action = mouse_action::wheel_down, .x = 0, .y = 0}, u"\x1bOB",
                   "1007 DECCKM down");
    (void)state.set_private_mode(private_mode::ansi, false);
    check_sequence(state, true, mouse_input_event{.action = mouse_action::wheel_right, .x = 0, .y = 0},
                   u"\x1b"
                   u"C",
                   "1007 VT52 right");
    reset_mouse_modes(state);
    (void)state.set_private_mode(private_mode::alternate_scroll, false);
    check_sequence(state, true, mouse_input_event{.action = mouse_action::wheel_up, .x = 0, .y = 0}, u"",
                   "1007 disabled");
    reset_mouse_modes(state);
    check_sequence(state, false, mouse_input_event{.action = mouse_action::wheel_up, .x = 0, .y = 0}, u"",
                   "1007 main screen");
    (void)state.set_private_mode(private_mode::mouse_tracking_any, true);
    (void)state.set_private_mode(private_mode::mouse_encoding_sgr, true);
    check_sequence(state, true, mouse_input_event{.action = mouse_action::wheel_up, .x = 0, .y = 0}, u"\x1b[<64;1;1M",
                   "tracking wins over 1007");

    // Consumers reset per-source filter state when the tracking generation
    // changes, but a no-op set must not discard that state.
    reset_mouse_modes(state);
    const auto initial_generation = state.mouse_tracking_generation();
    (void)state.set_private_mode(private_mode::mouse_tracking_button, true);
    const auto enabled_generation = state.mouse_tracking_generation();
    (void)state.set_private_mode(private_mode::mouse_tracking_button, true);
    const auto unchanged_generation = state.mouse_tracking_generation();
    (void)state.set_private_mode(private_mode::mouse_tracking_button, false);
    const auto reset_generation = state.mouse_tracking_generation();
    if (enabled_generation == initial_generation || unchanged_generation != enabled_generation ||
        reset_generation == enabled_generation)
    {
        std::fprintf(stderr, "FAIL: tracking generation\n");
        ++failures;
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "mouse input codec test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("mouse input codec test passed\n");
    return EXIT_SUCCESS;
}

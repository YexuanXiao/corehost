// Host VT keyboard encoding: DECCKM/ANSI-VT52, DECBKM, auto-repeat and Win32
// Input Mode 9001.

#include "key_input.hpp"

#include "libconsolestate/console_state.hpp"
#include "utility/raw_buffer.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace
{

int failures = 0;

void check(corehost::console::console_state &state, const corehost::console::key_input_event &event,
           std::u16string_view expected, const char *what)
{
    corehost::utility::raw_u16string output;
    const auto handled = corehost::console::try_encode_host_key(state, event, output);
    if (!handled || !std::equal(output.begin(), output.end(), expected.begin(), expected.end()))
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

void check_unhandled(corehost::console::console_state &state, const corehost::console::key_input_event &event,
                     const char *what)
{
    corehost::utility::raw_u16string output;
    if (corehost::console::try_encode_host_key(state, event, output) || !output.empty())
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

} // namespace

int main()
{
    using corehost::console::key_input_event;
    using corehost::console::private_mode;

    corehost::console::console_state state{40, 10};

    // DECCKM and VT52 cursor/function-key forms.
    state.reset_private_modes(true);
    check(state, key_input_event{.virtual_key = VK_UP, .scan_code = 0x48}, u"\x1b[A", "ANSI normal Up");
    (void)state.set_private_mode(private_mode::cursor_keys, true);
    check(state, key_input_event{.virtual_key = VK_UP, .scan_code = 0x48}, u"\x1bOA", "DECCKM Up");
    check(state, key_input_event{.virtual_key = VK_UP, .control_state = SHIFT_PRESSED}, u"\x1b[1;2A", "modified Up");
    (void)state.set_private_mode(private_mode::ansi, false);
    check(state, key_input_event{.virtual_key = VK_UP},
          u"\x1b"
          u"A",
          "VT52 Up");
    check(state, key_input_event{.virtual_key = VK_F1}, u"\x1bP", "VT52 F1");
    check(state, key_input_event{.virtual_key = VK_F5}, u"", "VT52 F5 ignored");
    check(state, key_input_event{.virtual_key = VK_F11}, u"\x1b", "VT52 F11");
    check(state, key_input_event{.virtual_key = VK_F12}, u"\x08", "VT52 F12");

    // DECBKM: conhost semantics (set => BS, reset => DEL, Ctrl inverts).
    for (const bool backarrow : {false, true})
    {
        state.reset_private_modes(true);
        (void)state.set_private_mode(private_mode::backarrow_application, backarrow);
        const char16_t plain = backarrow ? u'\x08' : u'\x7f';
        const char16_t inverted = backarrow ? u'\x7f' : u'\x08';
        check(state, key_input_event{.virtual_key = VK_BACK}, std::u16string_view{&plain, 1}, "DECBKM Backspace");
        check(state, key_input_event{.virtual_key = VK_BACK, .control_state = LEFT_CTRL_PRESSED},
              std::u16string_view{&inverted, 1}, "DECBKM Ctrl+Backspace");
        corehost::utility::raw_u16string alt_expected;
        alt_expected.push_back(u'\x1b');
        alt_expected.push_back(plain);
        check(state, key_input_event{.virtual_key = VK_BACK, .control_state = LEFT_ALT_PRESSED},
              std::u16string_view{alt_expected.data(), alt_expected.size()}, "DECBKM Alt+Backspace");
    }

    // Return: Ctrl+Return is LF; plain Return is CR.
    state.reset_private_modes(true);
    check(state, key_input_event{.virtual_key = VK_RETURN}, u"\r", "Return");
    check(state, key_input_event{.virtual_key = VK_RETURN, .control_state = LEFT_CTRL_PRESSED}, u"\n", "Ctrl+Return");

    // Auto-repeat mode and modifiers.
    state.reset_private_modes(true);
    check(state, key_input_event{.virtual_key = VK_SHIFT}, u"", "modifier key ignored");
    check(state, key_input_event{.virtual_key = VK_UP, .key_down = false}, u"", "key up ignored");
    (void)state.set_private_mode(private_mode::auto_repeat, false);
    check(state, key_input_event{.virtual_key = VK_UP, .key_repeat = true}, u"", "auto-repeat disabled drops repeat");
    check(state, key_input_event{.virtual_key = VK_UP, .key_repeat = false}, u"\x1b[A", "first press still reported");
    (void)state.set_private_mode(private_mode::auto_repeat, true);
    check(state, key_input_event{.virtual_key = VK_UP, .key_repeat = true}, u"\x1b[A",
          "auto-repeat enabled reports repeat");

    // Win32 Input Mode 9001 reports every key event, including key up,
    // modifiers and repeats, and bypasses the auto-repeat option.
    state.reset_private_modes(true);
    (void)state.set_private_mode(private_mode::win32_input, true);
    (void)state.set_private_mode(private_mode::auto_repeat, false);
    check(
        state,
        key_input_event{.virtual_key = 'A', .scan_code = 0x1e, .character = u'a', .repeat_count = 2, .key_down = true},
        u"\x1b[65;30;97;1;0;2_", "Win32 key down");
    check(state,
          key_input_event{.virtual_key = 'A', .scan_code = 0x1e, .character = 0, .repeat_count = 1, .key_down = false},
          u"\x1b[65;30;0;0;0;1_", "Win32 key up");
    check(state, key_input_event{.virtual_key = VK_SHIFT, .scan_code = 0x2a}, u"\x1b[16;42;0;1;0;1_", "Win32 modifier");
    check(state, key_input_event{.virtual_key = VK_UP, .key_repeat = true}, u"\x1b[38;0;0;1;0;1_",
          "Win32 repeat bypasses DECARM");
    check(state, key_input_event{.virtual_key = VK_BACK, .control_state = LEFT_CTRL_PRESSED}, u"\x1b[8;0;0;1;8;1_",
          "Win32 Backspace");
    check(state, key_input_event{.virtual_key = 0, .character = u'a', .key_down = true}, u"\x1b[0;0;97;1;0;1_",
          "Win32 text event");

    // Kitty flag 1 takes priority over Win32 input mode while active.
    state.reset_private_modes(true);
    (void)state.set_private_mode(private_mode::win32_input, true);
    state.set_kitty_keyboard_flags(1, 1);
    (void)state.set_private_mode(private_mode::cursor_keys, true);
    check(state, key_input_event{.virtual_key = VK_ESCAPE}, u"\x1b[27u", "Kitty Escape");
    check(state, key_input_event{.virtual_key = 'A', .character = 0, .control_state = LEFT_CTRL_PRESSED}, u"\x1b[97;5u",
          "Kitty Ctrl+A");
    check(state,
          key_input_event{.virtual_key = 'A', .character = u'A', .control_state = SHIFT_PRESSED | LEFT_ALT_PRESSED},
          u"\x1b[97;4u", "Kitty Shift+Alt+A");
    check(state, key_input_event{.virtual_key = VK_F1}, u"\x1b[P", "Kitty F1");
    check(state, key_input_event{.virtual_key = VK_F1, .control_state = SHIFT_PRESSED}, u"\x1b[1;2P", "Kitty Shift+F1");
    check(state, key_input_event{.virtual_key = VK_F1, .control_state = LEFT_CTRL_PRESSED}, u"\x1b[1;5P",
          "Kitty Ctrl+F1");
    check(state, key_input_event{.virtual_key = VK_F3}, u"\x1b[13~", "Kitty F3");
    check(state, key_input_event{.virtual_key = VK_F3, .control_state = SHIFT_PRESSED}, u"\x1b[13;2~",
          "Kitty Shift+F3");
    check(state, key_input_event{.virtual_key = VK_UP}, u"\x1b[A", "Kitty Up with DECCKM");
    check(state, key_input_event{.virtual_key = VK_UP, .control_state = SHIFT_PRESSED}, u"\x1b[1;2A", "Kitty Shift+Up");
    check(state, key_input_event{.virtual_key = VK_UP, .control_state = NUMLOCK_ON}, u"\x1b[1;129A",
          "Kitty NumLock+Up");
    check(state, key_input_event{.virtual_key = VK_INSERT, .control_state = SHIFT_PRESSED}, u"\x1b[2;2~",
          "Kitty Shift+Insert");
    check(state, key_input_event{.virtual_key = VK_F5}, u"\x1b[15~", "Kitty F5");
    check(state, key_input_event{.virtual_key = VK_F5, .control_state = SHIFT_PRESSED}, u"\x1b[15;2~",
          "Kitty Shift+F5");
    check(state, key_input_event{.virtual_key = VK_F5, .control_state = LEFT_CTRL_PRESSED}, u"\x1b[15;5~",
          "Kitty Ctrl+F5");
    check(state, key_input_event{.virtual_key = VK_F5, .control_state = NUMLOCK_ON}, u"\x1b[15;129~",
          "Kitty NumLock+F5");
    check(state, key_input_event{.virtual_key = VK_NUMPAD0}, u"\x1b[57399u", "Kitty Numpad0");
    check(state, key_input_event{.virtual_key = VK_NUMPAD0, .control_state = NUMLOCK_ON}, u"\x1b[57399;129u",
          "Kitty NumLock+Numpad0");
    check(state, key_input_event{.virtual_key = VK_SUBTRACT, .character = u'-', .control_state = LEFT_ALT_PRESSED},
          u"\x1b[57412;3u", "Kitty Alt+Subtract");
    check(state, key_input_event{.virtual_key = VK_NUMPAD0, .character = u'0', .control_state = LEFT_CTRL_PRESSED},
          u"\x1b[57399;5u", "Kitty Ctrl+Numpad0 text");
    check_unhandled(state, key_input_event{.virtual_key = VK_NUMPAD0, .character = u'0'}, "Kitty Numpad0 text");
    check_unhandled(state, key_input_event{.virtual_key = VK_NUMPAD0, .character = u'0', .control_state = NUMLOCK_ON},
                    "Kitty NumLock+Numpad0 text");
    check_unhandled(state, key_input_event{.virtual_key = VK_SUBTRACT, .character = u'-'}, "Kitty Subtract text");
    check(state, key_input_event{.virtual_key = VK_TAB, .control_state = SHIFT_PRESSED}, u"\x1b[9;2u",
          "Kitty Shift+Tab");
    check(state, key_input_event{.virtual_key = VK_RETURN, .control_state = LEFT_CTRL_PRESSED}, u"\x1b[13;5u",
          "Kitty Ctrl+Enter");
    check(state, key_input_event{.virtual_key = VK_ESCAPE, .key_down = false}, u"", "Kitty key release ignored");
    state.set_kitty_keyboard_flags(0, 1);
    check(state, key_input_event{.virtual_key = VK_ESCAPE}, u"\x1b[27;0;0;1;0;1_", "Win32 regains priority");
    (void)state.set_private_mode(private_mode::win32_input, false);
    check(state, key_input_event{.virtual_key = VK_UP}, u"\x1bOA", "Legacy DECCKM Up after Kitty");

    if (failures != 0)
    {
        std::fprintf(stderr, "key input codec test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("key input codec test passed\n");
    return EXIT_SUCCESS;
}

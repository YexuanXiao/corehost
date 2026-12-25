#include "window_input_translation.hpp"

#include <cstdio>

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
    using corehost::window::window_input_event;

    window_input_event key;
    key.type = window_input_event::kind::key;
    key.virtual_key = 0x41;
    key.scan_code = 0x1e;
    key.character = u'a';
    key.repeat_count = 2;
    key.key_down = false;
    key.key_repeat = true;
    key.shift = true;
    key.control = true;
    key.alt = true;
    const auto translated_key = corehost::window::key_input_from_window(key);
    check(translated_key.virtual_key == 0x41 && translated_key.scan_code == 0x1e && translated_key.character == u'a' &&
              translated_key.repeat_count == 2 && !translated_key.key_down && translated_key.key_repeat,
          "key fields are translated");
    const auto control_state = corehost::window::key_control_state(key);
    check((control_state & SHIFT_PRESSED) != 0 && (control_state & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) != 0 &&
              (control_state & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED)) != 0,
          "modifier flags are reflected in the control state");
    check(translated_key.control_state == control_state, "key input uses the translated control state");

    window_input_event mouse;
    mouse.type = window_input_event::kind::mouse;
    mouse.moved = true;
    const auto moved = corehost::window::mouse_input_from_window(mouse, 3, 4, 0x0005u);
    check(moved.action == corehost::console::mouse_action::move && moved.x == 3 && moved.y == 4 &&
              moved.pressed_buttons == 0x0005u,
          "move translation keeps cell and pressed buttons");

    mouse.moved = false;
    mouse.button = window_input_event::mouse_button::right;
    mouse.button_down = true;
    const auto press = corehost::window::mouse_input_from_window(mouse, 0, 0, 0);
    check(press.action == corehost::console::mouse_action::press &&
              press.button == corehost::console::mouse_button::right,
          "right button press is translated");
    mouse.button_down = false;
    const auto release = corehost::window::mouse_input_from_window(mouse, 0, 0, 0);
    check(release.action == corehost::console::mouse_action::release &&
              release.button == corehost::console::mouse_button::right,
          "right button release is translated");

    mouse.moved = false;
    mouse.wheel_delta = 120;
    mouse.wheel_horizontal = false;
    const auto wheel_up = corehost::window::mouse_input_from_window(mouse, 0, 0, 0);
    check(wheel_up.action == corehost::console::mouse_action::wheel_up, "vertical wheel is translated");
    mouse.wheel_horizontal = true;
    const auto wheel_right = corehost::window::mouse_input_from_window(mouse, 0, 0, 0);
    check(wheel_right.action == corehost::console::mouse_action::wheel_right, "horizontal wheel is translated");

    check(corehost::window::to_mouse_button(window_input_event::mouse_button::middle) ==
              corehost::console::mouse_button::middle,
          "middle button is translated");

    if (failures != 0)
    {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("window input translation test passed\n");
    return 0;
}

#pragma once

#include "libconsole/key_input.hpp"
#include "libconsole/mouse_input.hpp"
#include "window_input_event.hpp"

#include <Windows.h>

#include <cstdint>
#include <utility>

namespace corehost::window
{

[[nodiscard]] inline std::uint32_t key_control_state(const window_input_event &event) noexcept
{
    std::uint32_t state = 0;
    if (event.shift)
    {
        state |= SHIFT_PRESSED;
    }
    if (event.control)
    {
        if ((::GetKeyState(VK_LCONTROL) & 0x8000) != 0)
        {
            state |= LEFT_CTRL_PRESSED;
        }
        if ((::GetKeyState(VK_RCONTROL) & 0x8000) != 0)
        {
            state |= RIGHT_CTRL_PRESSED;
        }
        if ((state & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) == 0)
        {
            state |= LEFT_CTRL_PRESSED;
        }
    }
    if (event.alt)
    {
        if ((::GetKeyState(VK_LMENU) & 0x8000) != 0)
        {
            state |= LEFT_ALT_PRESSED;
        }
        if ((::GetKeyState(VK_RMENU) & 0x8000) != 0)
        {
            state |= RIGHT_ALT_PRESSED;
        }
        if ((state & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED)) == 0)
        {
            state |= LEFT_ALT_PRESSED;
        }
    }
    if ((event.scan_code & 0x0100) != 0)
    {
        state |= ENHANCED_KEY;
    }
    if ((::GetKeyState(VK_CAPITAL) & 0x0001) != 0)
    {
        state |= CAPSLOCK_ON;
    }
    if ((::GetKeyState(VK_NUMLOCK) & 0x0001) != 0)
    {
        state |= NUMLOCK_ON;
    }
    if ((::GetKeyState(VK_SCROLL) & 0x0001) != 0)
    {
        state |= SCROLLLOCK_ON;
    }
    return state;
}

[[nodiscard]] inline console::key_input_event key_input_from_window(const window_input_event &event) noexcept
{
    console::key_input_event key;
    key.virtual_key = event.virtual_key;
    key.scan_code = static_cast<std::uint16_t>(event.scan_code & 0x00FFu);
    key.character = event.character;
    key.control_state = key_control_state(event);
    key.repeat_count = event.repeat_count;
    key.key_down = event.key_down;
    key.key_repeat = event.key_repeat;
    return key;
}

[[nodiscard]] inline std::uint32_t pressed_mouse_buttons() noexcept
{
    std::uint32_t buttons = 0;
    if ((::GetKeyState(VK_LBUTTON) & 0x8000) != 0)
    {
        buttons |= 0x0001u;
    }
    if ((::GetKeyState(VK_RBUTTON) & 0x8000) != 0)
    {
        buttons |= 0x0002u;
    }
    if ((::GetKeyState(VK_MBUTTON) & 0x8000) != 0)
    {
        buttons |= 0x0004u;
    }
    return buttons;
}

[[nodiscard]] inline console::mouse_button to_mouse_button(window_input_event::mouse_button button) noexcept
{
    switch (button)
    {
    case window_input_event::mouse_button::left:
        return console::mouse_button::left;
    case window_input_event::mouse_button::middle:
        return console::mouse_button::middle;
    case window_input_event::mouse_button::right:
        return console::mouse_button::right;
    }
    std::unreachable();
}

[[nodiscard]] inline console::mouse_input_event mouse_input_from_window(const window_input_event &event, std::int32_t x,
                                                                        std::int32_t y,
                                                                        std::uint32_t pressed_buttons) noexcept
{
    console::mouse_input_event input;
    input.x = x;
    input.y = y;
    input.pressed_buttons = pressed_buttons;
    input.shift = event.shift;
    input.alt = event.alt;
    input.control = event.control;
    if (event.wheel_delta != 0)
    {
        if (event.wheel_horizontal)
        {
            input.action =
                event.wheel_delta > 0 ? console::mouse_action::wheel_right : console::mouse_action::wheel_left;
        }
        else
        {
            input.action = event.wheel_delta > 0 ? console::mouse_action::wheel_up : console::mouse_action::wheel_down;
        }
    }
    else if (event.moved)
    {
        input.action = console::mouse_action::move;
    }
    else
    {
        input.button = to_mouse_button(event.button);
        input.action = event.button_down ? console::mouse_action::press : console::mouse_action::release;
    }
    return input;
}

} // namespace corehost::window

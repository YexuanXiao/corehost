#pragma once

#include "libconsolestate/console_state.hpp"
#include "libconsolestate/private_mode.hpp"
#include "utility/numeric.hpp"
#include "utility/raw_buffer.hpp"

#include <cassert>
#include <cstdint>
#include <limits>
#include <utility>

namespace corehost::console
{

enum class mouse_button : std::uint8_t
{
    left,
    middle,
    right,
};

enum class mouse_action : std::uint8_t
{
    press,
    release,
    move,
    wheel_up,
    wheel_down,
    wheel_left,
    wheel_right,
};

struct mouse_input_event
{
    mouse_action action{mouse_action::move};
    std::int32_t x{};
    std::int32_t y{};
    mouse_button button{mouse_button::left};
    // Win32 button-state mask: left 0x1, right 0x2, middle 0x4.
    std::uint32_t pressed_buttons{};
    bool shift{};
    bool alt{};
    bool control{};
};

[[nodiscard]] constexpr bool is_wheel_action(mouse_action action) noexcept
{
    return action == mouse_action::wheel_up || action == mouse_action::wheel_down ||
           action == mouse_action::wheel_left || action == mouse_action::wheel_right;
}

[[nodiscard]] constexpr unsigned mouse_button_code(mouse_button button) noexcept
{
    switch (button)
    {
    case mouse_button::left:
        return 0;
    case mouse_button::middle:
        return 1;
    case mouse_button::right:
        return 2;
    }
    std::unreachable();
}

[[nodiscard]] constexpr unsigned pressed_mouse_button_code(std::uint32_t pressed) noexcept
{
    if ((pressed & 0x0001u) != 0)
        return 0;
    if ((pressed & 0x0004u) != 0)
        return 1;
    if ((pressed & 0x0002u) != 0)
        return 2;
    return 3;
}

[[nodiscard]] constexpr unsigned mouse_modifier_code(bool shift, bool alt, bool control) noexcept
{
    return (shift ? 0x04u : 0u) | (alt ? 0x08u : 0u) | (control ? 0x10u : 0u);
}

[[nodiscard]] constexpr bool mouse_tracking_accepts(mouse_tracking_mode mode, mouse_action action,
                                                    std::uint32_t pressed_buttons) noexcept
{
    if (mode == mouse_tracking_mode::none)
    {
        return false;
    }
    if (is_wheel_action(action))
    {
        return true;
    }
    if (action != mouse_action::move)
    {
        return true;
    }
    switch (mode)
    {
    case mouse_tracking_mode::button:
        return false;
    case mouse_tracking_mode::button_event:
        return (pressed_buttons & 0x0007u) != 0;
    case mouse_tracking_mode::any:
        return true;
    case mouse_tracking_mode::none:
        break;
    }
    std::unreachable();
}

// Builds the cursor-key sequence produced by mode 1007 on the alternate screen.
// The caller has already verified alternate-screen and no-mouse-tracking.
[[nodiscard]] inline utility::raw_u16string alternate_scroll_sequence(const console_state &state,
                                                                       mouse_action action)
{
    char16_t final = 0;
    switch (action)
    {
    case mouse_action::wheel_up:
        final = u'A';
        break;
    case mouse_action::wheel_down:
        final = u'B';
        break;
    case mouse_action::wheel_right:
        final = u'C';
        break;
    case mouse_action::wheel_left:
        final = u'D';
        break;
    default:
        return {};
    }
    if (!state.private_mode_enabled(private_mode::alternate_scroll))
    {
        return {};
    }
    if (!state.private_mode_enabled(private_mode::ansi))
    {
        return utility::raw_u16string{u'\x1b', final};
    }
    if (state.private_mode_enabled(private_mode::cursor_keys))
    {
        return utility::raw_u16string{u'\x1b', u'O', final};
    }
    return utility::raw_u16string{u'\x1b', u'[', final};
}

// Returns true when the host must treat the event as terminal input. A false
// result means the event falls through to the normal selection/scroll path.
[[nodiscard]] inline bool try_encode_vt_mouse(const console_state &state, bool alternate_active,
                                               const mouse_input_event &event, utility::raw_u16string &output)
{
    const auto tracking = state.tracking_mode();
    if (tracking == mouse_tracking_mode::none)
    {
        if (!alternate_active || !is_wheel_action(event.action))
        {
            return false;
        }
        const auto sequence = alternate_scroll_sequence(state, event.action);
        if (sequence.empty())
        {
            return false;
        }
        output = sequence;
        return true;
    }
    if (!mouse_tracking_accepts(tracking, event.action, event.pressed_buttons))
    {
        return false;
    }

    const auto encoding = state.mouse_encoding();
    const bool sgr = encoding == mouse_encoding_mode::sgr;
    const bool release = event.action == mouse_action::release;
    unsigned code = 0;
    switch (event.action)
    {
    case mouse_action::wheel_up:
        code = 64;
        break;
    case mouse_action::wheel_down:
        code = 65;
        break;
    case mouse_action::wheel_left:
        code = 66;
        break;
    case mouse_action::wheel_right:
        code = 67;
        break;
    case mouse_action::press:
        code = mouse_button_code(event.button);
        break;
    case mouse_action::release:
        code = sgr ? mouse_button_code(event.button) : 3;
        break;
    case mouse_action::move:
        code = pressed_mouse_button_code(event.pressed_buttons) + 0x20u;
        break;
    }
    code += mouse_modifier_code(event.shift, event.alt, event.control);

    assert(event.x >= 0 && event.y >= 0);
    if (sgr)
    {
        output.push_back(u'\x1b');
        output.push_back(u'[');
        output.push_back(u'<');
        utility::append_integer(output, code);
        output.push_back(u';');
        utility::append_integer(output, event.x + 1);
        output.push_back(u';');
        utility::append_integer(output, event.y + 1);
        output.push_back(release ? u'm' : u'M');
        return true;
    }

    if (encoding == mouse_encoding_mode::none)
    {
        // Default X10 coordinates are single printable characters.
        if (event.x > 94 || event.y > 94)
        {
            return false;
        }
    }
    else
    {
        constexpr auto max_coordinate = std::numeric_limits<short>::max() - 33;
        if (event.x > max_coordinate || event.y > max_coordinate)
        {
            return false;
        }
    }

    output.push_back(u'\x1b');
    output.push_back(u'[');
    output.push_back(u'M');
    output.push_back(static_cast<char16_t>(code + 32));
    output.push_back(static_cast<char16_t>(event.x + 33));
    output.push_back(static_cast<char16_t>(event.y + 33));
    return true;
}

} // namespace corehost::console

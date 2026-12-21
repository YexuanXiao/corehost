#pragma once

#include "input.hpp"
#include <Windows.h>

namespace corehost::consoleinput
{

inline std::optional<key_event> key_from_message(vtparser::vt_message_id id,
                                                 const vtparser::vt_message &message) noexcept
{
    if (id != vtparser::vt_message_id::key)
    {
        return std::nullopt;
    }

    const auto &payload = message.payload.key;
    if (payload.win32)
    {
        auto character = payload.character;
        // Win32 input mode reports Backspace as VK_BACK with 0x08, 0x7F or 0
        // in Uc. VT editors distinguish Backspace from Ctrl+H by 0x7F, so
        // normalize every Backspace spelling to DEL/0x7F.
        if (payload.virtual_key == 0x08 && (character == 0x08 || character == 0x7F || character == 0))
        {
            character = 0x7F;
        }
        return key_event{
            character,
            static_cast<virtual_key>(payload.virtual_key),
            payload.control_state,
            payload.scan_code,
            payload.repeat_count,
            payload.key_down,
        };
    }

    key_event event;
    switch (payload.code)
    {
    case vtparser::vt_key_code::up:
        event.key = virtual_key::up;
        break;
    case vtparser::vt_key_code::down:
        event.key = virtual_key::down;
        break;
    case vtparser::vt_key_code::left:
        event.key = virtual_key::left;
        break;
    case vtparser::vt_key_code::right:
        event.key = virtual_key::right;
        break;
    case vtparser::vt_key_code::home:
        event.key = virtual_key::home;
        break;
    case vtparser::vt_key_code::end:
        event.key = virtual_key::end;
        break;
    case vtparser::vt_key_code::insert:
        event.key = virtual_key::insert;
        break;
    case vtparser::vt_key_code::delete_:
        event.key = virtual_key::del;
        break;
    case vtparser::vt_key_code::page_up:
        event.key = virtual_key::page_up;
        break;
    case vtparser::vt_key_code::page_down:
        event.key = virtual_key::page_down;
        break;
    case vtparser::vt_key_code::f1:
        event.key = virtual_key::f1;
        break;
    case vtparser::vt_key_code::f2:
        event.key = virtual_key::f2;
        break;
    case vtparser::vt_key_code::f3:
        event.key = virtual_key::f3;
        break;
    case vtparser::vt_key_code::f4:
        event.key = virtual_key::f4;
        break;
    case vtparser::vt_key_code::f5:
        event.key = virtual_key::f5;
        break;
    case vtparser::vt_key_code::f6:
        event.key = virtual_key::f6;
        break;
    case vtparser::vt_key_code::f7:
        event.key = virtual_key::f7;
        break;
    case vtparser::vt_key_code::f8:
        event.key = virtual_key::f8;
        break;
    case vtparser::vt_key_code::f9:
        event.key = virtual_key::f9;
        break;
    case vtparser::vt_key_code::f10:
        event.key = virtual_key::f10;
        break;
    case vtparser::vt_key_code::f11:
        event.key = virtual_key::f11;
        break;
    case vtparser::vt_key_code::f12:
        event.key = virtual_key::f12;
        break;
    case vtparser::vt_key_code::tab:
        event.key = static_cast<virtual_key>(0x09);
        break;
    case vtparser::vt_key_code::invalid:
        return std::nullopt;
    }

    const int vt_modifiers = payload.modifiers > 0 ? payload.modifiers - 1 : 0;
    std::uint32_t state = 0;
    if ((vt_modifiers & 1) != 0)
    {
        state |= 0x0010u; // SHIFT_PRESSED
    }
    if ((vt_modifiers & 2) != 0)
    {
        state |= 0x0002u; // LEFT_ALT_PRESSED
    }
    if ((vt_modifiers & 4) != 0)
    {
        state |= 0x0008u; // LEFT_CTRL_PRESSED
    }
    if (payload.enhanced)
    {
        state |= 0x0100u; // ENHANCED_KEY
    }
    event.control_state = state;
    event.character = payload.character;
    event.scan_code = payload.scan_code;
    event.repeat_count = payload.repeat_count;
    event.key_down = payload.key_down;
    return event;
}

[[nodiscard]] inline std::optional<mouse_event> mouse_from_message(vtparser::vt_message_id id,
                                                                   const vtparser::vt_message &message,
                                                                   std::uint32_t *current_buttons) noexcept
{
    if (id != vtparser::vt_message_id::mouse_sgr)
    {
        return std::nullopt;
    }
    mouse_event event;
    event.x = message.payload.mouse.x;
    event.y = message.payload.mouse.y;
    const auto encoding = message.payload.mouse.encoding;
    const bool wheel = (encoding & 0x40) != 0;
    const bool motion = (encoding & 0x20) != 0;
    const auto base = encoding & 0x03;
    std::uint32_t buttons = current_buttons != nullptr ? *current_buttons : 0;

    if (wheel)
    {
        const bool horizontal = base >= 2;
        event.event_flags = horizontal ? 0x0008 : 0x0004;
        const short delta = (base == 0 || base == 2) ? 120 : -120;
        event.button_state = buttons | (static_cast<std::uint32_t>(static_cast<std::uint16_t>(delta)) << 16);
    }
    else if (message.payload.mouse.release || base == 3)
    {
        buttons = 0;
    }
    else if (!motion)
    {
        switch (base)
        {
        case 0:
            buttons = 0x0001;
            break;
        case 1:
            buttons = 0x0004;
            break;
        case 2:
            buttons = 0x0002;
            break;
        default:
            break;
        }
        event.button_state = buttons;
    }
    else
    {
        event.event_flags |= 0x0001;
        event.button_state = buttons;
    }

    if ((encoding & 0x04) != 0)
    {
        event.control_state |= 0x0010;
    }
    if ((encoding & 0x08) != 0)
    {
        event.control_state |= 0x0002;
    }
    if ((encoding & 0x10) != 0)
    {
        event.control_state |= 0x0008;
    }
    if (current_buttons != nullptr)
    {
        *current_buttons = buttons;
    }
    return event;
}
} // namespace corehost::consoleinput
#pragma once

#include "input.hpp"
#include <Windows.h>

namespace corehost::consoleinput
{

inline std::optional<key_event> key_from_message(vtparser::vt_message_id id,
                                                 const vtparser::vt_message &message) noexcept
{
    if (id == vtparser::vt_message_id::win32_input_key)
    {
        auto character = message.payload.win32_key.uc;
        // Win32 input mode reports Backspace as VK_BACK with 0x08, 0x7F or 0
        // in Uc. VT editors distinguish Backspace from Ctrl+H by 0x7F, so
        // normalize every Backspace spelling to DEL/0x7F.
        if (static_cast<std::uint16_t>(message.payload.win32_key.vk) == 0x08 &&
            (character == 0x08 || character == 0x7F || character == 0))
        {
            character = 0x7F;
        }
        return key_event{
            character,
            static_cast<virtual_key>(message.payload.win32_key.vk),
            static_cast<std::uint32_t>(message.payload.win32_key.control_state),
            static_cast<std::uint16_t>(message.payload.win32_key.sc),
            static_cast<std::uint16_t>(message.payload.win32_key.repeat_count),
            message.payload.win32_key.key_down,
        };
    }

    key_event event;
    switch (id)
    {
    case vtparser::vt_message_id::key_ctrl_up:
        event.key = virtual_key::up;
        event.control_state = 0x0008;
        break;
    case vtparser::vt_message_id::key_ctrl_down:
        event.key = virtual_key::down;
        event.control_state = 0x0008;
        break;
    case vtparser::vt_message_id::key_ctrl_left:
        event.key = virtual_key::left;
        event.control_state = 0x0008;
        break;
    case vtparser::vt_message_id::key_ctrl_right:
        event.key = virtual_key::right;
        event.control_state = 0x0008;
        break;
    case vtparser::vt_message_id::key_up:
        event.key = virtual_key::up;
        break;
    case vtparser::vt_message_id::key_down:
        event.key = virtual_key::down;
        break;
    case vtparser::vt_message_id::key_left:
        event.key = virtual_key::left;
        break;
    case vtparser::vt_message_id::key_right:
        event.key = virtual_key::right;
        break;
    case vtparser::vt_message_id::key_home:
        event.key = virtual_key::home;
        break;
    case vtparser::vt_message_id::key_end:
        event.key = virtual_key::end;
        break;
    case vtparser::vt_message_id::key_insert:
        event.key = virtual_key::insert;
        break;
    case vtparser::vt_message_id::key_delete:
        event.key = virtual_key::del;
        break;
    case vtparser::vt_message_id::key_page_up:
        event.key = virtual_key::page_up;
        break;
    case vtparser::vt_message_id::key_page_down:
        event.key = virtual_key::page_down;
        break;
    case vtparser::vt_message_id::key_f1:
        event.key = virtual_key::f1;
        break;
    case vtparser::vt_message_id::key_f2:
        event.key = virtual_key::f2;
        break;
    case vtparser::vt_message_id::key_f3:
        event.key = virtual_key::f3;
        break;
    case vtparser::vt_message_id::key_f4:
        event.key = virtual_key::f4;
        break;
    case vtparser::vt_message_id::key_f5:
        event.key = virtual_key::f5;
        break;
    case vtparser::vt_message_id::key_f6:
        event.key = virtual_key::f6;
        break;
    case vtparser::vt_message_id::key_f7:
        event.key = virtual_key::f7;
        break;
    case vtparser::vt_message_id::key_f8:
        event.key = virtual_key::f8;
        break;
    case vtparser::vt_message_id::key_f9:
        event.key = virtual_key::f9;
        break;
    case vtparser::vt_message_id::key_f10:
        event.key = virtual_key::f10;
        break;
    case vtparser::vt_message_id::key_f11:
        event.key = virtual_key::f11;
        break;
    case vtparser::vt_message_id::key_f12:
        event.key = virtual_key::f12;
        break;
    default:
        return std::nullopt;
    }

    // dwControlKeyState 由序列的修饰键参数算出。ENHANCED_KEY 标记键盘左侧的键簇：
    // `~` 序列产生的按键要置，SS3 产生的不置。两种写法共用 key_* 这些 id，
    // 因此 `~` 的处理把编号写进 count.value，只有它们带这个标志。
    if (id != vtparser::vt_message_id::key_ctrl_up && id != vtparser::vt_message_id::key_ctrl_down &&
        id != vtparser::vt_message_id::key_ctrl_left && id != vtparser::vt_message_id::key_ctrl_right)
    {
        const int vt_modifiers = message.payload.count.modifier > 0 ? message.payload.count.modifier - 1 : 0;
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
        switch (id)
        {
        case vtparser::vt_message_id::key_home:
        case vtparser::vt_message_id::key_end:
        case vtparser::vt_message_id::key_insert:
        case vtparser::vt_message_id::key_delete:
        case vtparser::vt_message_id::key_page_up:
        case vtparser::vt_message_id::key_page_down:
            // `~` 序列会把编号写进 count.value；SS3 不写，此时不加 ENHANCED_KEY。
            if (message.payload.count.value != 0)
            {
                state |= 0x0100u; // ENHANCED_KEY
            }
            break;
        default:
            break;
        }
        event.control_state = state;
    }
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
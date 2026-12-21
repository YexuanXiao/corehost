#pragma once

#include "libconsolestate/console_state.hpp"
#include "libconsolestate/private_mode.hpp"
#include "utility/numeric.hpp"
#include "utility/raw_buffer.hpp"

#include <Windows.h>

#include <cstdint>

namespace corehost::console
{

struct key_input_event
{
    std::uint16_t virtual_key{};
    std::uint16_t scan_code{};
    char16_t character{};
    std::uint32_t control_state{};
    std::uint16_t repeat_count{1};
    bool key_down{true};
    bool key_repeat{};
};

[[nodiscard]] inline bool key_is_modifier(std::uint16_t virtual_key) noexcept
{
    return (virtual_key >= VK_SHIFT && virtual_key <= VK_MENU) || (virtual_key >= VK_LSHIFT && virtual_key <= VK_RMENU);
}

[[nodiscard]] inline bool key_shift(std::uint32_t control_state) noexcept
{
    return (control_state & SHIFT_PRESSED) != 0;
}

[[nodiscard]] inline bool key_alt(std::uint32_t control_state) noexcept
{
    return (control_state & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED)) != 0;
}

[[nodiscard]] inline bool key_control(std::uint32_t control_state) noexcept
{
    return (control_state & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) != 0;
}

[[nodiscard]] inline char16_t control_character(char16_t character) noexcept
{
    if (character >= u'@' && character <= u'~')
    {
        return static_cast<char16_t>(character & 0x1F);
    }
    if (character == u' ')
    {
        return 0;
    }
    if (character == u'/')
    {
        return 0x1F;
    }
    if (character == u'?')
    {
        return 0x7F;
    }
    if (character >= u'2' && character <= u'8')
    {
        static constexpr char16_t numeric[]{0, 27, 28, 29, 30, 31, 127};
        return numeric[character - u'2'];
    }
    return character;
}

inline void append_win32_key_sequence(utility::raw_u16string &output, const key_input_event &key)
{
    output.push_back(u'\x1b');
    output.push_back(u'[');
    utility::append_integer(output, key.virtual_key);
    output.push_back(u';');
    utility::append_integer(output, key.scan_code);
    output.push_back(u';');
    utility::append_integer(output, static_cast<unsigned>(key.character));
    output.push_back(u';');
    utility::append_integer(output, key.key_down ? 1u : 0u);
    output.push_back(u';');
    utility::append_integer(output, key.control_state);
    output.push_back(u';');
    utility::append_integer(output, key.repeat_count);
    output.push_back(u'_');
}

inline void append_csi_key(utility::raw_u16string &output, unsigned code, char16_t final, unsigned modifiers)
{
    output.push_back(u'\x1b');
    output.push_back(u'[');
    utility::append_integer(output, code);
    if (modifiers != 1)
    {
        output.push_back(u';');
        utility::append_integer(output, modifiers);
    }
    output.push_back(final);
}

inline void append_kitty_key(utility::raw_u16string &output, unsigned codepoint, unsigned modifiers)
{
    output.push_back(u'\x1b');
    output.push_back(u'[');
    utility::append_integer(output, codepoint);
    if (modifiers != 1)
    {
        output.push_back(u';');
        utility::append_integer(output, modifiers);
    }
    output.push_back(u'u');
}

[[nodiscard]] inline unsigned kitty_modifiers(const key_input_event &key, bool functional) noexcept
{
    unsigned modifiers = 1 + (key_shift(key.control_state) ? 1u : 0u) + (key_alt(key.control_state) ? 2u : 0u) +
                         (key_control(key.control_state) ? 4u : 0u);
    if (functional)
    {
        if ((key.control_state & CAPSLOCK_ON) != 0)
        {
            modifiers |= 64;
        }
        if ((key.control_state & NUMLOCK_ON) != 0)
        {
            modifiers |= 128;
        }
    }
    return modifiers;
}

[[nodiscard]] inline bool kitty_text_key(const key_input_event &key, unsigned &codepoint) noexcept
{
    const auto vk = key.virtual_key;
    if (vk >= 'A' && vk <= 'Z')
    {
        codepoint = static_cast<unsigned>(u'a' + (vk - 'A'));
        return true;
    }
    if (vk >= '0' && vk <= '9')
    {
        codepoint = static_cast<unsigned>(u'0' + (vk - '0'));
        return true;
    }
    if (vk == VK_SPACE)
    {
        codepoint = static_cast<unsigned>(u' ');
        return true;
    }
    switch (vk)
    {
    case VK_OEM_1:
        codepoint = static_cast<unsigned>(u';');
        return true;
    case VK_OEM_PLUS:
        codepoint = static_cast<unsigned>(u'=');
        return true;
    case VK_OEM_COMMA:
        codepoint = static_cast<unsigned>(u',');
        return true;
    case VK_OEM_MINUS:
        codepoint = static_cast<unsigned>(u'-');
        return true;
    case VK_OEM_PERIOD:
        codepoint = static_cast<unsigned>(u'.');
        return true;
    case VK_OEM_2:
        codepoint = static_cast<unsigned>(u'/');
        return true;
    case VK_OEM_3:
        codepoint = static_cast<unsigned>(u'`');
        return true;
    case VK_OEM_4:
        codepoint = static_cast<unsigned>(u'[');
        return true;
    case VK_OEM_5:
        codepoint = static_cast<unsigned>(u'\\');
        return true;
    case VK_OEM_6:
        codepoint = static_cast<unsigned>(u']');
        return true;
    case VK_OEM_7:
        codepoint = static_cast<unsigned>(u'\'');
        return true;
    default:
        return false;
    }
}

[[nodiscard]] inline bool kitty_disambiguate_key(const key_input_event &key, utility::raw_u16string &output)
{
    const auto vk = key.virtual_key;
    const bool shift = key_shift(key.control_state);
    const bool alt = key_alt(key.control_state);
    const bool control = key_control(key.control_state);
    const unsigned modifiers = 1 + (shift ? 1u : 0u) + (alt ? 2u : 0u) + (control ? 4u : 0u);
    const unsigned functional_modifiers = kitty_modifiers(key, true);

    if (vk == VK_ESCAPE || (vk == 0 && key.character == u'\x1b'))
    {
        append_kitty_key(output, 27, functional_modifiers);
        return true;
    }

    if (vk == VK_BACK || vk == VK_TAB || (vk == VK_RETURN && (key.control_state & ENHANCED_KEY) == 0))
    {
        if (modifiers > 1)
        {
            const auto codepoint = vk == VK_BACK ? 127u : vk == VK_TAB ? 9u : 13u;
            append_kitty_key(output, codepoint, kitty_modifiers(key, false));
            return true;
        }
    }

    if (vk >= VK_F1 && vk <= VK_F4)
    {
        const auto final = static_cast<char16_t>(u'P' + (vk - VK_F1));
        if (vk == VK_F3)
        {
            if (functional_modifiers == 1)
            {
                output.append(u"\x1b[13~");
            }
            else
            {
                append_csi_key(output, 1, u'R', functional_modifiers);
            }
            return true;
        }
        if (functional_modifiers == 1)
        {
            output.push_back(u'\x1b');
            output.push_back(u'[');
            output.push_back(final);
        }
        else
        {
            append_csi_key(output, 1, final, functional_modifiers);
        }
        return true;
    }

    unsigned numpad = 0;
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
    {
        numpad = 57399u + (vk - VK_NUMPAD0);
    }
    else
    {
        switch (vk)
        {
        case VK_RETURN:
            if ((key.control_state & ENHANCED_KEY) != 0)
            {
                numpad = 57414;
            }
            break;
        case VK_DECIMAL:
            numpad = 57409;
            break;
        case VK_DIVIDE:
            numpad = 57410;
            break;
        case VK_MULTIPLY:
            numpad = 57411;
            break;
        case VK_SUBTRACT:
            numpad = 57412;
            break;
        case VK_ADD:
            numpad = 57413;
            break;
        default:
            break;
        }
    }
    if (numpad != 0)
    {
        append_kitty_key(output, numpad, kitty_modifiers(key, true));
        return true;
    }

    unsigned codepoint = 0;
    if (kitty_text_key(key, codepoint) && (alt || control) &&
        !(alt && control && key.character > 0x1F && key.character != 0x7F))
    {
        append_kitty_key(output, codepoint, kitty_modifiers(key, false));
        return true;
    }
    return false;
}

// Returns true when the key event is fully handled by host VT input,
// including events intentionally dropped for this mode set. It returns false
// for ordinary text that the caller should pass through its normal text path.
[[nodiscard]] inline bool try_encode_host_key(const console_state &state, const key_input_event &key,
                                              utility::raw_u16string &output)
{
    const bool kitty = state.kitty_keyboard_flags() != 0;
    if (state.private_mode_enabled(private_mode::win32_input) && !kitty)
    {
        append_win32_key_sequence(output, key);
        return true;
    }
    if (!key.key_down)
    {
        return true;
    }
    if (key_is_modifier(key.virtual_key))
    {
        return true;
    }
    if (key.key_repeat && !state.private_mode_enabled(private_mode::auto_repeat))
    {
        return true;
    }

    const bool ansi = state.private_mode_enabled(private_mode::ansi);
    const bool cursor_keys = state.private_mode_enabled(private_mode::cursor_keys);
    const bool shift = key_shift(key.control_state);
    const bool alt = key_alt(key.control_state);
    const bool control = key_control(key.control_state);
    const unsigned modifiers = 1 + (shift ? 1u : 0u) + (alt ? 2u : 0u) + (control ? 4u : 0u);
    const auto vk = key.virtual_key;

    if (kitty && kitty_disambiguate_key(key, output))
    {
        return true;
    }

    // Backspace: DECBKM set sends BS, reset sends DEL, Ctrl inverts. This
    // matches TerminalInput and its unit tests.
    if (vk == VK_BACK || (vk == 0 && (key.character == u'\b' || key.character == u'\x7f')))
    {
        const bool backarrow = state.private_mode_enabled(private_mode::backarrow_application);
        const char16_t character = (control == backarrow) ? u'\x7f' : u'\x08';
        if (alt && ansi)
        {
            output.push_back(u'\x1b');
        }
        output.push_back(character);
        return true;
    }
    if (vk == VK_TAB || (vk == 0 && key.character == u'\t'))
    {
        if (alt && ansi)
        {
            output.push_back(u'\x1b');
        }
        if (shift)
        {
            output.push_back(u'\x1b');
            output.push_back(u'[');
            output.push_back(u'Z');
        }
        else
        {
            output.push_back(u'\t');
        }
        return true;
    }
    if (vk == VK_ESCAPE || (vk == 0 && key.character == u'\x1b'))
    {
        output.push_back(u'\x1b');
        return true;
    }
    if (vk == VK_RETURN)
    {
        if (alt && ansi)
        {
            output.push_back(u'\x1b');
        }
        // Ctrl+Enter maps to LF; plain Enter maps to CR. LineFeed mode is
        // outside the private-mode scope, so CRLF for it is not selected here.
        output.push_back(control ? u'\n' : u'\r');
        return true;
    }

    const auto append_cursor = [&](char16_t final) {
        if (!ansi)
        {
            output.push_back(u'\x1b');
            output.push_back(final);
            return;
        }
        if (modifiers == 1)
        {
            output.push_back(u'\x1b');
            output.push_back(cursor_keys ? u'O' : u'[');
            output.push_back(final);
            return;
        }
        append_csi_key(output, 1, final, modifiers);
    };
    switch (vk)
    {
    case VK_UP:
        append_cursor(u'A');
        return true;
    case VK_DOWN:
        append_cursor(u'B');
        return true;
    case VK_RIGHT:
        append_cursor(u'C');
        return true;
    case VK_LEFT:
        append_cursor(u'D');
        return true;
    case VK_HOME:
        append_cursor(u'H');
        return true;
    case VK_END:
        append_cursor(u'F');
        return true;
    case VK_CLEAR:
        append_cursor(u'E');
        return true;
    case VK_INSERT:
    case VK_DELETE:
    case VK_PRIOR:
    case VK_NEXT: {
        if (!ansi)
        {
            return true;
        }
        unsigned code = 0;
        switch (vk)
        {
        case VK_INSERT:
            code = 2;
            break;
        case VK_DELETE:
            code = 3;
            break;
        case VK_PRIOR:
            code = 5;
            break;
        case VK_NEXT:
            code = 6;
            break;
        default:
            break;
        }
        append_csi_key(output, code, u'~', modifiers);
        return true;
    }
    case VK_F1:
    case VK_F2:
    case VK_F3:
    case VK_F4: {
        const char16_t final = static_cast<char16_t>(u'P' + (vk - VK_F1));
        if (!ansi || modifiers == 1)
        {
            output.push_back(u'\x1b');
            if (ansi)
            {
                output.push_back(u'O');
            }
            output.push_back(final);
            return true;
        }
        append_csi_key(output, 1, final, modifiers);
        return true;
    }
    case VK_F5:
    case VK_F6:
    case VK_F7:
    case VK_F8:
    case VK_F9:
    case VK_F10:
    case VK_F11:
    case VK_F12:
    case VK_F13:
    case VK_F14:
    case VK_F15:
    case VK_F16:
    case VK_F17:
    case VK_F18:
    case VK_F19:
    case VK_F20: {
        if (!ansi)
        {
            if (vk == VK_F11)
            {
                output.push_back(u'\x1b');
            }
            else if (vk == VK_F12)
            {
                output.push_back(u'\x08');
            }
            else if (vk == VK_F13)
            {
                output.push_back(u'\n');
            }
            return true;
        }
        static constexpr unsigned codes[]{15, 17, 18, 19, 20, 21, 23, 24, 25, 26, 28, 29, 31, 32, 33, 34};
        append_csi_key(output, codes[vk - VK_F5], u'~', modifiers);
        return true;
    }
    default:
        break;
    }
    return false;
}

} // namespace corehost::console

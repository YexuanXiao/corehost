#pragma once

#include "vtstate.hpp"

namespace corehost::vtstate
{

// Applies the parser messages implemented so far. Returns false when the
// message is not a screen/console state change handled by this module.
[[nodiscard]] inline bool apply(vtparser::vt_message_id id, const vtparser::vt_message &message,
                                screen::screen_buffer &buffer, console::console_state &state, state_applier &applier)
{
    switch (id)
    {
    case vtparser::vt_message_id::text:
        // The parser never emits an empty text message, so the applier can rely
        // on a non-empty run instead of re-checking it on the hot path.
        assert(!message.payload.text_run.text.empty());
        applier.apply_text(message, buffer, state);
        return true;
    case vtparser::vt_message_id::repeat_character:
        applier.apply_repeat_character(message, buffer, state);
        return true;
    case vtparser::vt_message_id::cursor_position:
        applier.apply_cursor_position(message, buffer, state);
        return true;
    case vtparser::vt_message_id::bell:
        ++state.bell_count;
        state.output.bell_changed = true;
        return true;
    case vtparser::vt_message_id::char_backspace:
        if (buffer.cursor_x() > 0)
        {
            buffer.set_cursor_position(buffer.cursor_x() - 1, buffer.cursor_y());
        }
        return true;
    case vtparser::vt_message_id::next_line:
        applier.apply_next_line(buffer, state);
        return true;
    case vtparser::vt_message_id::line_feed:
        applier.apply_line_feed(buffer, state);
        return true;
    case vtparser::vt_message_id::set_line_rendition:
        applier.apply_line_rendition(message, buffer, state);
        return true;
    case vtparser::vt_message_id::screen_alignment_pattern:
        applier.apply_screen_alignment_pattern(buffer, state);
        return true;
    case vtparser::vt_message_id::osc8_hyperlink:
        applier.apply_hyperlink(message, buffer, state);
        return true;
    case vtparser::vt_message_id::resize_window:
        applier.apply_resize_window(message, buffer, state);
        return true;
    case vtparser::vt_message_id::cpr_response:
        applier.apply_cpr(message, buffer, state);
        return true;
    case vtparser::vt_message_id::cursor_relative:
        applier.apply_cursor_relative(message, buffer, state);
        return true;
    case vtparser::vt_message_id::cursor_next_line:
        applier.apply_cursor_line_relative(message, buffer, state, 1);
        return true;
    case vtparser::vt_message_id::cursor_prev_line:
        applier.apply_cursor_line_relative(message, buffer, state, -1);
        return true;
    case vtparser::vt_message_id::carriage_return:
        buffer.set_cursor_position(std::size_t{0}, buffer.cursor_y());
        return true;
    case vtparser::vt_message_id::cursor_backward_tab: {
        auto column = buffer.cursor_x();
        const auto stops = static_cast<std::size_t>(message.payload.count.value > 0 ? message.payload.count.value : 1);
        for (std::size_t i = 0; i < stops; ++i)
        {
            column = state.previous_tab_stop(column);
        }
        buffer.set_cursor_position(column, buffer.cursor_y());
        return true;
    }
    case vtparser::vt_message_id::cursor_forward_tab: {
        auto column = buffer.cursor_x();
        const auto stops = static_cast<std::size_t>(message.payload.count.value > 0 ? message.payload.count.value : 1);
        for (std::size_t i = 0; i < stops; ++i)
        {
            column = state.next_tab_stop(column);
        }
        buffer.set_cursor_position(column, buffer.cursor_y());
        return true;
    }
    case vtparser::vt_message_id::noop:
        return true;
    case vtparser::vt_message_id::tab_stop:
        applier.apply_tab_stop(message.payload.tab_stop.action, buffer, state);
        return true;
    case vtparser::vt_message_id::designate_charset:
        applier.apply_charset(message.payload.charset.kind == vtparser::vt_charset_kind::dec_line_drawing, state,
                              message.payload.charset.slot);
        return true;
    case vtparser::vt_message_id::charset_shift:
        if (!message.payload.charset_shift.single)
        {
            state.set_gl_charset(message.payload.charset_shift.slot);
        }
        return true;
    case vtparser::vt_message_id::keypad_mode:
        state.set_keypad_application(message.payload.keypad.application);
        return true;
    case vtparser::vt_message_id::index:
        applier.apply_index(buffer, state);
        return true;
    case vtparser::vt_message_id::reverse_index:
        applier.apply_reverse_index(buffer, state);
        return true;
    case vtparser::vt_message_id::private_mode:
        applier.apply_private_mode(message, buffer, state);
        return true;
    case vtparser::vt_message_id::ansi_mode:
        for (const auto mode : message.payload.ansi_mode.modes)
        {
            switch (mode)
            {
            case 4:
                state.insert_mode = message.payload.ansi_mode.enabled;
                break;
            case 20:
                state.set_line_feed_new_line(message.payload.ansi_mode.enabled);
                break;
            default:
                break;
            }
        }
        return true;
    case vtparser::vt_message_id::kitty_keyboard: {
        const auto &payload = message.payload.kitty_keyboard;
        switch (payload.action)
        {
        case vtparser::vt_kitty_keyboard_action::set:
            state.set_kitty_keyboard_flags(payload.flags, payload.mode);
            break;
        case vtparser::vt_kitty_keyboard_action::push:
            state.push_kitty_keyboard_flags(payload.flags);
            break;
        case vtparser::vt_kitty_keyboard_action::pop:
            state.pop_kitty_keyboard_flags(payload.mode);
            break;
        case vtparser::vt_kitty_keyboard_action::query:
            break;
        }
        return true;
    }
    case vtparser::vt_message_id::reset:
        if (message.payload.reset.kind == vtparser::vt_reset_payload::scope::full)
        {
            applier.apply_hard_reset(buffer, state);
        }
        else
        {
            applier.apply_soft_reset(buffer, state);
        }
        return true;
    case vtparser::vt_message_id::set_window_title:
        applier.apply_window_title(message, state);
        return true;
    case vtparser::vt_message_id::set_working_directory:
        state.cwd.assign(message.payload.cwd.data(), message.payload.cwd.size());
        state.output.cwd_changed = true;
        return true;
    case vtparser::vt_message_id::clipboard: {
        const auto &payload = message.payload.clipboard;
        if (payload.kind == vtparser::vt_clipboard_payload::action::read)
        {
            assert(false);
            return true;
        }
        state.clipboard_text.clear();
        if (!payload.text.empty())
        {
            state.clipboard_text.assign(payload.text.data(), payload.text.size());
        }
        state.output.clipboard_write = true;
        return true;
    }
    case vtparser::vt_message_id::window_visibility:
        applier.apply_window_visibility(message.payload.visibility.visible, state);
        return true;
    case vtparser::vt_message_id::set_cursor_shape:
        applier.apply_cursor_shape(message, state);
        return true;
    case vtparser::vt_message_id::save_cursor:
        applier.apply_save_cursor(buffer, state);
        return true;
    case vtparser::vt_message_id::restore_cursor:
        applier.apply_restore_cursor(buffer, state);
        return true;
    case vtparser::vt_message_id::terminal_color: {
        const auto &payload = message.payload.color;
        if (payload.action == vtparser::vt_color_action::query)
        {
            assert(false);
            return true;
        }
        if (payload.action == vtparser::vt_color_action::set)
        {
            assert(payload.color.kind == vtparser::vt_sgr_color_kind::rgb);
            const auto rgb = (static_cast<std::uint32_t>(payload.color.value) << 16) |
                             (static_cast<std::uint32_t>(payload.color.g) << 8) | payload.color.b;
            switch (payload.target)
            {
            case vtparser::vt_color_target::palette:
                applier.apply_palette_color(message, state);
                break;
            case vtparser::vt_color_target::foreground:
                state.set_terminal_foreground(rgb);
                break;
            case vtparser::vt_color_target::background:
                state.set_terminal_background(rgb);
                break;
            case vtparser::vt_color_target::cursor:
                state.set_terminal_cursor(rgb);
                break;
            }
            return true;
        }
        switch (payload.target)
        {
        case vtparser::vt_color_target::palette:
            if (payload.index < 0)
            {
                state.reset_terminal_palette();
            }
            else
            {
                state.reset_terminal_palette_entry(static_cast<std::size_t>(payload.index));
            }
            break;
        case vtparser::vt_color_target::foreground:
            state.reset_terminal_foreground();
            break;
        case vtparser::vt_color_target::background:
            state.reset_terminal_background();
            break;
        case vtparser::vt_color_target::cursor:
            state.reset_terminal_cursor();
            break;
        }
        return true;
    }
    case vtparser::vt_message_id::set_scrolling_region:
        applier.apply_scroll_region(message, buffer, state);
        return true;
    case vtparser::vt_message_id::set_left_right_margin:
        applier.apply_left_right_margin(message, buffer, state);
        return true;
    case vtparser::vt_message_id::scroll:
        applier.apply_scroll(message, buffer, state);
        return true;
    case vtparser::vt_message_id::erase_characters:
        applier.apply_erase_characters(message, buffer, state);
        return true;
    case vtparser::vt_message_id::insert_lines:
        applier.apply_insert_lines(message, buffer, state);
        return true;
    case vtparser::vt_message_id::delete_lines:
        applier.apply_delete_lines(message, buffer, state);
        return true;
    case vtparser::vt_message_id::insert_characters:
        applier.apply_insert_characters(message, buffer, state);
        return true;
    case vtparser::vt_message_id::delete_characters:
        applier.apply_delete_characters(message, buffer, state);
        return true;
    case vtparser::vt_message_id::insert_columns:
        applier.apply_insert_columns(message, buffer, state);
        return true;
    case vtparser::vt_message_id::delete_columns:
        applier.apply_delete_columns(message, buffer, state);
        return true;
    case vtparser::vt_message_id::sgr:
        applier.apply_sgr(message, buffer, state);
        return true;
    case vtparser::vt_message_id::semantic_prompt_mark:
        applier.apply_semantic_prompt(message, buffer, state);
        return true;
    case vtparser::vt_message_id::erase_in_line:
        applier.apply_erase_in_line(message, buffer, state);
        return true;
    case vtparser::vt_message_id::erase_in_display:
        applier.apply_erase_in_display(message, buffer, state);
        return true;
    case vtparser::vt_message_id::set_character_protection:
        state.character_protected = message.payload.protection.protected_mode;
        return true;
    case vtparser::vt_message_id::show_desktop_notification:
        state.notification_title.clear();
        state.notification_body.clear();
        if (!message.payload.notification.title.empty())
        {
            state.notification_title.assign(message.payload.notification.title.data(),
                                            message.payload.notification.title.size());
        }
        if (!message.payload.notification.body.empty())
        {
            state.notification_body.assign(message.payload.notification.body.data(),
                                           message.payload.notification.body.size());
        }
        state.output.notification_changed = true;
        return true;
    default:
        return false;
    }
}

} // namespace corehost::vtstate

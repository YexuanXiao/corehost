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
    case vtparser::vt_message_id::continue_text:
    case vtparser::vt_message_id::text_ascii:
        // The parser never emits an empty text message, so the applier can rely
        // on a non-empty run instead of re-checking it on the hot path. The id
        // says whether the block is pure ASCII, so it is passed down instead of
        // a separate flag.
        assert(!message.payload.text.empty());
        applier.apply_text(message, buffer, state, id);
        return true;
    case vtparser::vt_message_id::cursor_position:
        applier.apply_cursor_position(message, buffer, state);
        return true;
    case vtparser::vt_message_id::bell:
        ++state.bell_count;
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
    case vtparser::vt_message_id::osc8_hyperlink:
        applier.apply_hyperlink(message, buffer, state);
        return true;
    case vtparser::vt_message_id::resize_window:
        applier.apply_resize_window(message, buffer, state);
        return true;
    case vtparser::vt_message_id::use_alternate_buffer:
        applier.apply_alternate_buffer(true, buffer, state);
        return true;
    case vtparser::vt_message_id::use_main_buffer:
        applier.apply_alternate_buffer(false, buffer, state);
        return true;
    case vtparser::vt_message_id::cursor_horiz_absolute:
        applier.apply_cursor_horizontal_absolute(message, buffer, state);
        return true;
    case vtparser::vt_message_id::cursor_vert_absolute:
        applier.apply_cursor_vertical_absolute(message, buffer, state);
        return true;
    case vtparser::vt_message_id::cpr_response:
        applier.apply_cpr(message, buffer, state);
        return true;
    case vtparser::vt_message_id::cursor_up:
        applier.apply_cursor_relative(message, buffer, state, 0, -1);
        return true;
    case vtparser::vt_message_id::cursor_down:
        applier.apply_cursor_relative(message, buffer, state, 0, 1);
        return true;
    case vtparser::vt_message_id::cursor_forward:
        applier.apply_cursor_relative(message, buffer, state, 1, 0);
        return true;
    case vtparser::vt_message_id::cursor_backward:
        applier.apply_cursor_relative(message, buffer, state, -1, 0);
        return true;
    case vtparser::vt_message_id::cursor_next_line:
        applier.apply_cursor_relative(message, buffer, state, 0, 1);
        buffer.set_cursor_position(std::size_t{0}, buffer.cursor_y());
        return true;
    case vtparser::vt_message_id::cursor_prev_line:
        applier.apply_cursor_relative(message, buffer, state, 0, -1);
        buffer.set_cursor_position(std::size_t{0}, buffer.cursor_y());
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
    // `CSI I` 无参数：输出方向按 CHT 1 处理（输入方向在 ingress 里是焦点进入）。
    case vtparser::vt_message_id::focus_in:
        buffer.set_cursor_position(state.next_tab_stop(buffer.cursor_x()), buffer.cursor_y());
        return true;
    // `CSI O` 无参数：输出方向没有动作（输入方向是焦点离开）。
    case vtparser::vt_message_id::focus_out:
        return true;
    case vtparser::vt_message_id::horizontal_tab_set:
        applier.apply_tab_stop(0, buffer, state);
        return true;
    case vtparser::vt_message_id::tab_clear_current:
        applier.apply_tab_stop(1, buffer, state);
        return true;
    case vtparser::vt_message_id::tab_clear_all:
        applier.apply_tab_stop(2, buffer, state);
        return true;
    case vtparser::vt_message_id::designate_charset_line_drawing:
        applier.apply_charset(true, state);
        return true;
    case vtparser::vt_message_id::designate_charset_ascii:
        applier.apply_charset(false, state);
        return true;
    case vtparser::vt_message_id::keypad_app_mode:
        state.set_keypad_application(true);
        return true;
    case vtparser::vt_message_id::keypad_numeric_mode:
        state.set_keypad_application(false);
        return true;
    case vtparser::vt_message_id::index:
        applier.apply_index(buffer, state);
        return true;
    case vtparser::vt_message_id::reverse_index:
        applier.apply_reverse_index(buffer, state);
        return true;
    case vtparser::vt_message_id::cursor_keys_app_mode:
        state.set_private_mode(1, true);
        return true;
    case vtparser::vt_message_id::cursor_keys_normal_mode:
        state.set_private_mode(1, false);
        return true;
    case vtparser::vt_message_id::cursor_enable_blinking:
        state.set_private_mode(12, true);
        return true;
    case vtparser::vt_message_id::cursor_disable_blinking:
        state.set_private_mode(12, false);
        return true;
    case vtparser::vt_message_id::set_private_mode:
        applier.apply_private_mode(message, buffer, state);
        return true;
    case vtparser::vt_message_id::soft_reset:
        applier.apply_soft_reset(buffer, state);
        return true;
    case vtparser::vt_message_id::full_reset:
        applier.apply_hard_reset(buffer, state);
        return true;
    case vtparser::vt_message_id::set_columns_80:
    case vtparser::vt_message_id::set_columns_132:
        applier.apply_columns(message, buffer, state);
        return true;
    case vtparser::vt_message_id::set_window_title:
        applier.apply_window_title(message, state);
        return true;
    case vtparser::vt_message_id::window_show:
        applier.apply_window_visibility(true, state);
        return true;
    case vtparser::vt_message_id::window_hide:
        applier.apply_window_visibility(false, state);
        return true;
    case vtparser::vt_message_id::set_cursor_shape:
        applier.apply_cursor_shape(message, state);
        return true;
    case vtparser::vt_message_id::cursor_show:
        applier.apply_cursor_visibility(true, state);
        return true;
    case vtparser::vt_message_id::cursor_hide:
        applier.apply_cursor_visibility(false, state);
        return true;
    case vtparser::vt_message_id::save_cursor:
    case vtparser::vt_message_id::ansi_save_cursor:
        applier.apply_save_cursor(buffer, state);
        return true;
    case vtparser::vt_message_id::restore_cursor:
    case vtparser::vt_message_id::ansi_restore_cursor:
        applier.apply_restore_cursor(buffer, state);
        return true;
    case vtparser::vt_message_id::set_palette_color:
        applier.apply_palette_color(message, state);
        return true;
    case vtparser::vt_message_id::set_scrolling_region:
        applier.apply_scroll_region(message, buffer, state);
        return true;
    case vtparser::vt_message_id::scroll_up:
        applier.apply_scroll(message, buffer, state, true);
        return true;
    case vtparser::vt_message_id::scroll_down:
        applier.apply_scroll(message, buffer, state, false);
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
    default:
        return false;
    }
}

} // namespace corehost::vtstate

#pragma once

#include "libconsolestate/console_state.hpp"
#include "control.hpp"
#include "sgr.hpp"
#include "libvtparser/vt_parser.hpp"

#include <cassert>
#include <cstdint>
#include <utility>

namespace corehost::vtstate
{

enum class terminal_query_kind
{
    none,
    cursor_position,
    extended_cursor_position,
    operating_status,
    device_attributes,
    secondary_device_attributes,
    tertiary_device_attributes,
    decrqss,
    palette_color,
    terminal_color,
    text_area_pixels,
    cell_size_pixels,
    text_area_chars,
    xtgettcap,
    xtversion,
    clipboard_read,
    vt52_identify,
    private_mode,
    ansi_mode,
    kitty_keyboard,
};

[[nodiscard]] inline terminal_query_kind terminal_query_kind_of(vtparser::vt_message_id id,
                                                                const vtparser::vt_message &message) noexcept
{
    switch (id)
    {
    case vtparser::vt_message_id::terminal_query:
        switch (message.payload.terminal_query.kind)
        {
        case vtparser::vt_terminal_query_kind::cursor_position:
            return terminal_query_kind::cursor_position;
        case vtparser::vt_terminal_query_kind::extended_cursor_position:
            return terminal_query_kind::extended_cursor_position;
        case vtparser::vt_terminal_query_kind::operating_status:
            return terminal_query_kind::operating_status;
        case vtparser::vt_terminal_query_kind::device_attributes:
            return terminal_query_kind::device_attributes;
        case vtparser::vt_terminal_query_kind::secondary_device_attributes:
            return terminal_query_kind::secondary_device_attributes;
        case vtparser::vt_terminal_query_kind::tertiary_device_attributes:
            return terminal_query_kind::tertiary_device_attributes;
        case vtparser::vt_terminal_query_kind::decrqss:
            return terminal_query_kind::decrqss;
        case vtparser::vt_terminal_query_kind::vt52_identify:
            return terminal_query_kind::vt52_identify;
        case vtparser::vt_terminal_query_kind::text_area_pixels:
            return terminal_query_kind::text_area_pixels;
        case vtparser::vt_terminal_query_kind::cell_size_pixels:
            return terminal_query_kind::cell_size_pixels;
        case vtparser::vt_terminal_query_kind::text_area_chars:
            return terminal_query_kind::text_area_chars;
        case vtparser::vt_terminal_query_kind::xtgettcap:
            return terminal_query_kind::xtgettcap;
        case vtparser::vt_terminal_query_kind::xtversion:
            return terminal_query_kind::xtversion;
        }
        return terminal_query_kind::none;
    case vtparser::vt_message_id::terminal_color:
        if (message.payload.color.action != vtparser::vt_color_action::query)
        {
            return terminal_query_kind::none;
        }
        return message.payload.color.target == vtparser::vt_color_target::palette ? terminal_query_kind::palette_color
                                                                                  : terminal_query_kind::terminal_color;
    case vtparser::vt_message_id::clipboard:
        return message.payload.clipboard.kind == vtparser::vt_clipboard_payload::action::read
                   ? terminal_query_kind::clipboard_read
                   : terminal_query_kind::none;
    case vtparser::vt_message_id::private_mode:
        return message.payload.private_mode.query ? terminal_query_kind::private_mode : terminal_query_kind::none;
    case vtparser::vt_message_id::ansi_mode:
        return message.payload.ansi_mode.query ? terminal_query_kind::ansi_mode : terminal_query_kind::none;
    case vtparser::vt_message_id::kitty_keyboard:
        return message.payload.kitty_keyboard.action == vtparser::vt_kitty_keyboard_action::query
                   ? terminal_query_kind::kitty_keyboard
                   : terminal_query_kind::none;
    default:
        return terminal_query_kind::none;
    }
}

[[nodiscard]] inline bool is_terminal_query(vtparser::vt_message_id id, const vtparser::vt_message &message) noexcept
{
    return terminal_query_kind_of(id, message) != terminal_query_kind::none;
}

// Reports the cursor in the coordinate system used by CPR: origin mode makes
// the position relative to the left/top scrolling margins, matching the
// coordinate system used by CUP/CHA/VPA.
[[nodiscard]] inline std::pair<unsigned, unsigned> cursor_report_position(const console::console_state &state,
                                                                          const screen::screen_buffer &screen) noexcept
{
    const auto row = static_cast<unsigned>(screen.cursor_y());
    const auto column = static_cast<unsigned>(screen.cursor_x());
    if (!state.private_mode_enabled(console::private_mode::origin))
    {
        return {row, column};
    }
    const auto top = static_cast<unsigned>(state.scroll_top());
    const auto left = static_cast<unsigned>(state.scroll_left());
    return {row >= top ? row - top : 0u, column >= left ? column - left : 0u};
}

// Builds the terminal's reply to a VT query. This is the single place that
// maps a parsed query message to its reply; callers must not inspect raw
// sequences or maintain their own query dispatch.
template <typename String>
[[nodiscard]] bool append_terminal_response(vtparser::vt_message_id id, const vtparser::vt_message &message,
                                            const console::console_state &state, const screen::screen_buffer &screen,
                                            String &output)
{
    switch (terminal_query_kind_of(id, message))
    {
    case terminal_query_kind::cursor_position: {
        const auto [row, column] = cursor_report_position(state, screen);
        vtserializer::append_cursor_position_response(output, row, column);
        return true;
    }
    case terminal_query_kind::extended_cursor_position: {
        const auto [row, column] = cursor_report_position(state, screen);
        vtserializer::append_extended_cursor_position_response(output, row, column, 1);
        return true;
    }
    case terminal_query_kind::operating_status:
        vtserializer::append_operating_status_response(output);
        return true;
    case terminal_query_kind::device_attributes:
        vtserializer::append_device_attributes_response(output);
        return true;
    case terminal_query_kind::secondary_device_attributes:
        vtserializer::append_secondary_device_attributes_response(output);
        return true;
    case terminal_query_kind::tertiary_device_attributes:
        vtserializer::append_tertiary_device_attributes_response(output);
        return true;
    case terminal_query_kind::palette_color: {
        const auto index = message.payload.color.index;
        assert(index >= 0 && index < static_cast<short>(state.colors.indexed.size()));
        vtserializer::append_osc_color_response(output, 4, state.colors.indexed[static_cast<std::size_t>(index)],
                                                index);
        return true;
    }
    case terminal_query_kind::terminal_color: {
        const auto target = message.payload.color.target;
        const auto resource = target == vtparser::vt_color_target::foreground   ? 10u
                              : target == vtparser::vt_color_target::background ? 11u
                                                                                : 12u;
        const auto color = target == vtparser::vt_color_target::foreground   ? state.colors.foreground
                           : target == vtparser::vt_color_target::background ? state.colors.background
                                                                             : state.colors.cursor;
        vtserializer::append_osc_color_response(output, resource, color);
        return true;
    }
    case terminal_query_kind::text_area_pixels: {
        if (!state.metrics.valid())
        {
            return false;
        }
        const auto height =
            static_cast<unsigned>(screen.height()) * static_cast<unsigned>(state.metrics.cell_height_px);
        const auto width = static_cast<unsigned>(screen.width()) * static_cast<unsigned>(state.metrics.cell_width_px);
        vtserializer::append_xtwinops_size_response(output, 4, height, width);
        return true;
    }
    case terminal_query_kind::cell_size_pixels: {
        if (!state.metrics.valid())
        {
            return false;
        }
        vtserializer::append_xtwinops_size_response(output, 6, static_cast<unsigned>(state.metrics.cell_height_px),
                                                    static_cast<unsigned>(state.metrics.cell_width_px));
        return true;
    }
    case terminal_query_kind::text_area_chars: {
        vtserializer::append_xtwinops_size_response(output, 8, static_cast<unsigned>(screen.height()),
                                                    static_cast<unsigned>(screen.width()));
        return true;
    }
    case terminal_query_kind::xtgettcap: {
        const auto &keys = message.payload.terminal_query.xtgettcap_keys;
        for (const auto key : keys)
        {
            if (key == u8"TN")
            {
                const std::u16string_view value = state.terminal_name.empty()
                                                      ? std::u16string_view{u"corehost"}
                                                      : std::u16string_view{state.terminal_name};
                vtserializer::append_xtgettcap_response(output, key, value, true);
            }
            else if (key == u8"Co" || key == u8"colors")
            {
                vtserializer::append_xtgettcap_response(output, key, u"256", true);
            }
            else if (key == u8"RGB")
            {
                vtserializer::append_xtgettcap_response(output, key, u"8", true);
            }
            else
            {
                vtserializer::append_xtgettcap_response(output, key, {}, false);
            }
        }
        return true;
    }
    case terminal_query_kind::xtversion:
        vtserializer::append_xtversion_response(output, state.terminal_program, state.terminal_program_version);
        return true;
    case terminal_query_kind::clipboard_read:
        return false;
    case terminal_query_kind::decrqss: {
        switch (message.payload.terminal_query.decrqss)
        {
        case vtparser::vt_decrqss_setting::sgr:
            output.append(u"\x1bP1$r");
            vtserializer::append_sgr_parameters(output, screen.styles().at(state.default_style));
            output.append(u"\x1b\\");
            return true;
        case vtparser::vt_decrqss_setting::top_bottom_margins:
            output.append(u"\x1bP1$r");
            utility::append_integer(output, static_cast<int>(state.scroll_top()) + 1);
            output.push_back(u';');
            utility::append_integer(output, static_cast<int>(state.scroll_bottom()) + 1);
            output.append(u"r\x1b\\");
            return true;
        case vtparser::vt_decrqss_setting::left_right_margins:
            output.append(u"\x1bP1$r");
            utility::append_integer(output, static_cast<int>(state.scroll_left()) + 1);
            output.push_back(u';');
            utility::append_integer(output, static_cast<int>(state.scroll_right()) + 1);
            output.append(u"s\x1b\\");
            return true;
        case vtparser::vt_decrqss_setting::cursor_style: {
            const auto &cursor = state.cursor();
            unsigned code = 0;
            if (!cursor.default_shape)
            {
                const auto shape = config::resolve_cursor_shape(cursor.style, config::cursor_shape::beam);
                switch (shape)
                {
                case config::cursor_shape::block:
                    code = 1;
                    break;
                case config::cursor_shape::underline:
                    code = 3;
                    break;
                case config::cursor_shape::beam:
                default:
                    code = 5;
                    break;
                }
                if (!cursor.blinking)
                {
                    ++code;
                }
            }
            output.append(u"\x1bP1$r");
            utility::append_integer(output, static_cast<int>(code));
            output.append(u" q\x1b\\");
            return true;
        }
        case vtparser::vt_decrqss_setting::invalid:
        default:
            output.append(u"\x1bP0$r\x1b\\");
            return true;
        }
    }
    case terminal_query_kind::vt52_identify:
        vtserializer::append_vt52_device_attributes_response(output);
        return true;
    case terminal_query_kind::private_mode: {
        const auto &payload = message.payload.private_mode;
        const auto number = payload.modes.empty() ? 0 : payload.modes.front();
        const auto mode = console::private_mode_from_number(static_cast<std::uint16_t>(number));
        unsigned status = 0;
        if (mode != console::private_mode::invalid)
        {
            const auto &definition = console::private_mode_definition_for(mode);
            switch (definition.query)
            {
            case console::private_mode_query_kind::temporary:
                status = state.private_mode_enabled(mode) ? 1 : 2;
                break;
            case console::private_mode_query_kind::permanent:
                assert(mode == console::private_mode::text_measurement);
                status = state.measurement == config::text_measurement::graphemes ? 3 : 4;
                break;
            case console::private_mode_query_kind::derived:
                assert(mode == console::private_mode::alternate_screen ||
                       mode == console::private_mode::alternate_screen_no_save ||
                       mode == console::private_mode::alternate_screen_clear);
                status = screen.alternate_active() ? 1 : 2;
                break;
            case console::private_mode_query_kind::action:
                status = 0;
                break;
            }
        }
        vtserializer::append_private_mode_response(output, static_cast<unsigned>(number), status);
        return true;
    }
    case terminal_query_kind::ansi_mode: {
        const auto &payload = message.payload.ansi_mode;
        const auto number = payload.modes.empty() ? 0 : payload.modes.front();
        unsigned status = 0;
        switch (number)
        {
        case 4:
            status = state.insert_mode ? 1 : 2;
            break;
        case 20:
            status = state.line_feed_new_line() ? 1 : 2;
            break;
        default:
            break;
        }
        vtserializer::append_ansi_mode_response(output, static_cast<unsigned>(number), status);
        return true;
    }
    case terminal_query_kind::kitty_keyboard:
        vtserializer::append_kitty_keyboard_response(output, state.kitty_keyboard_flags());
        return true;
    case terminal_query_kind::none:
        return false;
    }
    std::unreachable();
}

} // namespace corehost::vtstate

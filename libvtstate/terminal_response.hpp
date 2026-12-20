#pragma once

#include "libconsolestate/console_state.hpp"
#include "control.hpp"
#include "libvtparser/vt_parser.hpp"

#include <cstdint>
#include <utility>

namespace corehost::vtstate
{

enum class terminal_query_kind
{
    none,
    cursor_position,
    device_attributes,
    vt52_identify,
    private_mode,
};

[[nodiscard]] inline terminal_query_kind terminal_query_kind_of(vtparser::vt_message_id id,
                                                                const vtparser::vt_message &message) noexcept
{
    switch (id)
    {
    case vtparser::vt_message_id::report_cursor_position:
        return terminal_query_kind::cursor_position;
    case vtparser::vt_message_id::device_attributes:
        return terminal_query_kind::device_attributes;
    case vtparser::vt_message_id::vt52_identify:
        return terminal_query_kind::vt52_identify;
    case vtparser::vt_message_id::private_mode:
        return message.payload.private_mode.query ? terminal_query_kind::private_mode : terminal_query_kind::none;
    default:
        return terminal_query_kind::none;
    }
}

[[nodiscard]] inline bool is_terminal_query(vtparser::vt_message_id id, const vtparser::vt_message &message) noexcept
{
    return terminal_query_kind_of(id, message) != terminal_query_kind::none;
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
    case terminal_query_kind::cursor_position:
        vtserializer::append_cursor_position_response(output, static_cast<unsigned>(screen.cursor_y()),
                                                      static_cast<unsigned>(screen.cursor_x()));
        return true;
    case terminal_query_kind::device_attributes:
        vtserializer::append_device_attributes_response(output);
        return true;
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
    case terminal_query_kind::none:
        return false;
    }
    std::unreachable();
}

} // namespace corehost::vtstate

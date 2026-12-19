#pragma once

#include "libconsolestate/console_state.hpp"
#include "control.hpp"
#include "libvtparser/vt_parser.hpp"

namespace corehost::vtstate
{

// Builds the terminal's reply to a VT query. This is the single place that
// maps a parsed query message to its reply; callers must not inspect raw
// sequences or maintain their own query dispatch.
template <typename String>
[[nodiscard]] bool append_terminal_response(vtparser::vt_message_id id, const vtparser::vt_message &message,
                                            const console::console_state &state,
                                            const screen::screen_buffer &screen, String &output)
{
    switch (id)
    {
    case vtparser::vt_message_id::report_cursor_position:
        vtserializer::append_cursor_position_response(output, static_cast<unsigned>(screen.cursor_y()),
                                                      static_cast<unsigned>(screen.cursor_x()));
        return true;
    case vtparser::vt_message_id::device_attributes:
        vtserializer::append_device_attributes_response(output);
        return true;
    case vtparser::vt_message_id::vt52_identify:
        vtserializer::append_vt52_device_attributes_response(output);
        return true;
    case vtparser::vt_message_id::private_mode: {
        const auto &payload = message.payload.private_mode;
        if (!payload.query)
        {
            return false;
        }
        const auto number = payload.modes.empty() ? 0 : payload.modes.front();
        const auto mode = console::private_mode_from_number(static_cast<std::uint16_t>(number));
        unsigned status = 0;
        if (mode != console::private_mode::invalid)
        {
            if (mode == console::private_mode::alternate_screen)
            {
                status = screen.alternate_active() ? 1 : 2;
            }
            else if (mode == console::private_mode::text_measurement)
            {
                status = state.measurement == config::text_measurement::graphemes
                             ? 3
                             : 4;
            }
            else
            {
                status = state.private_mode_enabled(mode) ? 1 : 2;
            }
        }
        vtserializer::append_private_mode_response(output, static_cast<unsigned>(number), status);
        return true;
    }
    default:
        return false;
    }
}

} // namespace corehost::vtstate

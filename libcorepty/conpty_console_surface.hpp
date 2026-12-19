#pragma once

#include "pipe_carrier.hpp"
#include "libvtparser/vt_parser.hpp"
#include "utility/raw_buffer.hpp"

#include <cassert>
#include <string_view>
#include <utility>

namespace corehost::conpty
{

// ConPTY is attached to a terminal. Application-originated VT that the terminal
// must own is forwarded verbatim in write order, and local query responses are
// suppressed because the terminal answers them.
class conpty_console_surface
{
  public:
    conpty_console_surface() noexcept = default;

    explicit conpty_console_surface(pipe_carrier &carrier) noexcept : carrier_{&carrier}
    {
    }

    void forward_application_vt(const vtparser::vt_parse_result &result)
    {
        if (!should_forward(result))
        {
            return;
        }
        assert(carrier_ != nullptr);
        assert(!result.raw_sequence.empty());
        carrier_->forward_application_vt(result.raw_sequence);
    }

    template <typename InputChannel>
    void deliver_terminal_query(utility::raw_u16string &&, InputChannel &) noexcept
    {
        // The raw query has already been forwarded. The terminal's answer will
        // arrive through the input pipe and is delivered as a response.
    }

  private:
    [[nodiscard]] static bool should_forward(const vtparser::vt_parse_result &result) noexcept
    {
        switch (result.id)
        {
        case vtparser::vt_message_id::unknown_sequence:
            return true;
        case vtparser::vt_message_id::report_cursor_position:
        case vtparser::vt_message_id::device_attributes:
            return true;
        case vtparser::vt_message_id::private_mode:
            return result.message.payload.private_mode.query;
        default:
            return false;
        }
    }

    pipe_carrier *carrier_{};
};

} // namespace corehost::conpty

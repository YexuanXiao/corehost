#pragma once

#include "pipe_carrier.hpp"
#include "libvtparser/vt_parser.hpp"
#include "utility/raw_buffer.hpp"

#include <cassert>
#include <cstdint>
#include <string_view>
#include <utility>

namespace corehost::conpty
{

// ConPTY is attached to a terminal. Application-originated VT that the terminal
// must own is forwarded verbatim in write order, and local query responses are
// suppressed because the terminal answers them. Mode, cursor-shape and reset
// commands are never re-synthesized from final console state.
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
        carrier_->flush_pending_output();
        carrier_->forward_application_vt(result.raw_sequence);
        if (result.id == vtparser::vt_message_id::full_reset)
        {
            reassert_host_modes();
        }
        else if (result.id == vtparser::vt_message_id::private_mode)
        {
            reassert_reset_host_modes(result.message);
        }
    }

    // Console API changes must reach the terminal through the same ordering
    // point as application VT. Host surfaces have no terminal and do nothing.
    void on_console_api_auto_wrap(bool enabled)
    {
        assert(carrier_ != nullptr);
        carrier_->flush_pending_output();
        carrier_->write_private_mode(u8"7", enabled);
    }

    void on_console_api_cursor_visibility(bool visible)
    {
        assert(carrier_ != nullptr);
        carrier_->flush_pending_output();
        carrier_->write_private_mode(u8"25", visible);
    }

    void on_console_api_mouse_input(bool enabled)
    {
        assert(carrier_ != nullptr);
        carrier_->flush_pending_output();
        carrier_->write_mouse_input_mode(enabled);
    }

    void on_console_api_alternate_screen(bool enabled)
    {
        assert(carrier_ != nullptr);
        carrier_->flush_pending_output();
        carrier_->write_private_mode(u8"1049", enabled);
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
        if (result.vt52)
        {
            return true;
        }
        switch (result.id)
        {
        case vtparser::vt_message_id::unknown_sequence:
        case vtparser::vt_message_id::report_cursor_position:
        case vtparser::vt_message_id::device_attributes:
        case vtparser::vt_message_id::private_mode:
        case vtparser::vt_message_id::set_cursor_shape:
        case vtparser::vt_message_id::soft_reset:
        case vtparser::vt_message_id::full_reset:
        case vtparser::vt_message_id::set_left_right_margin:
        case vtparser::vt_message_id::dcs_sequence:
        case vtparser::vt_message_id::apc_sequence:
            return true;
        default:
            return false;
        }
    }

    void reassert_reset_host_modes(const vtparser::vt_message &message)
    {
        const auto &mode = message.payload.private_mode;
        if (mode.query || mode.enabled)
        {
            return;
        }
        bool reassert_focus = false;
        bool reassert_win32_input = false;
        for (const auto number : mode.modes)
        {
            switch (console::private_mode_from_number(static_cast<std::uint16_t>(number)))
            {
            case console::private_mode::focus_events:
                reassert_focus = true;
                break;
            case console::private_mode::win32_input:
                reassert_win32_input = true;
                break;
            default:
                break;
            }
        }
        if (reassert_focus)
        {
            carrier_->write_private_mode(u8"1004", true);
        }
        if (reassert_win32_input)
        {
            carrier_->write_private_mode(u8"9001", true);
        }
    }

    void reassert_host_modes()
    {
        carrier_->write_private_mode(u8"1004", true);
        carrier_->write_private_mode(u8"9001", true);
    }

    pipe_carrier *carrier_{};
};

} // namespace corehost::conpty

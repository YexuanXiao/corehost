#pragma once

#include "console_state.hpp"
#include "input.hpp"
#include "libvtstate/terminal_response.hpp"
#include "utility/raw_buffer.hpp"

#include <cassert>
#include <utility>

namespace corehost::console
{

// Terminal-less environment (host window and headless console hosts). It has
// no terminal output, answers VT queries locally, and never forwards raw
// application VT.
struct host_console_surface
{
    static constexpr bool owns_terminal_queries = true;

    void begin_application_vt() noexcept
    {
    }

    void commit_application_vt(const vtparser::vt_parse_result &, bool) noexcept
    {
    }

    void end_application_vt() noexcept
    {
    }

    void on_console_api_auto_wrap(bool) noexcept
    {
    }

    void on_console_api_cursor_visibility(bool) noexcept
    {
    }

    void on_console_api_mouse_input(bool) noexcept
    {
    }

    void on_console_api_alternate_screen(bool) noexcept
    {
    }

    template <typename InputChannel>
    void deliver_terminal_query(utility::raw_u16string &&response, InputChannel &input)
    {
        input.push(consoleinput::input_event{std::move(response)});
    }
};

// One query path shared by every console host. Detection and response
// construction are common; the Surface decides whether the response is
// delivered locally or dropped because the terminal owns the answer.
template <typename Surface, typename InputChannel>
[[nodiscard]] bool handle_terminal_query(Surface &surface, const vtparser::vt_parse_result &result,
                                         console_state &state, const screen::screen_buffer &screen, InputChannel &input)
{
    if (!vtstate::is_terminal_query(result.id, result.message))
    {
        return false;
    }
    if constexpr (Surface::owns_terminal_queries)
    {
        if (result.id == vtparser::vt_message_id::clipboard &&
            result.message.payload.clipboard.kind == vtparser::vt_clipboard_payload::action::read)
        {
            state.output.clipboard_read = true;
            return true;
        }
        utility::raw_u16string response;
        const bool appended = vtstate::append_terminal_response(result.id, result.message, state, screen, response);
        if (appended)
        {
            surface.deliver_terminal_query(std::move(response), input);
        }
    }
    return true;
}

} // namespace corehost::console

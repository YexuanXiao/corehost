#pragma once

#include "console_surface.hpp"

#include "libconsolestate/console_state.hpp"
#include "libscreen/screen_buffer.hpp"
#include "libvtparser/vt_parser.hpp"
#include "libvtstate/vtstate.hpp"

#include <cassert>

namespace corehost::console
{

// Mode command and API-sync transaction boundary. Local mode effects remain in
// the shared state_applier; this type owns the Surface interaction for
// application mode commands and console API mode changes.
template <typename Surface>
class private_mode_engine
{
  public:
    private_mode_engine(Surface &surface, screen::screen_buffer &screen, console_state &state,
                        consoleinput::input_channel &input, vtstate::state_applier &applier) noexcept
        : surface_{surface}, screen_{screen}, state_{state}, input_{input}, applier_{applier}
    {
    }

    private_mode_engine(const private_mode_engine &) = delete;
    private_mode_engine &operator=(const private_mode_engine &) = delete;

    // Applies one parsed application VT private-mode command. Queries are
    // answered by the Surface; set/reset commands use the shared local
    // semantics. The raw sequence itself is committed by the caller.
    bool apply_application(const vtparser::vt_parse_result &result)
    {
        assert(result.id == vtparser::vt_message_id::private_mode);
        if (result.message.payload.private_mode.query)
        {
            return handle_terminal_query(surface_, result, state_, screen_, input_);
        }
        applier_.apply_private_mode(result.message, screen_, state_);
        return true;
    }

    void set_console_api_output_mode(std::uint32_t mode)
    {
        const bool previous_wrap = state_.private_mode_enabled(private_mode::auto_wrap);
        const bool new_wrap = (mode & 0x0002) != 0;
        state_.output_mode = mode & ~std::uint32_t{0x0002};
        (void)state_.set_private_mode(private_mode::auto_wrap, new_wrap);
        if (previous_wrap != new_wrap)
        {
            surface_.on_console_api_auto_wrap(new_wrap);
        }
    }

    void set_console_api_cursor_visibility(bool visible)
    {
        (void)state_.set_private_mode(private_mode::cursor_visible, visible);
        surface_.on_console_api_cursor_visibility(visible);
    }

    void set_console_api_mouse_input(bool enabled)
    {
        surface_.on_console_api_mouse_input(enabled);
    }

    void set_console_api_alternate_screen(bool alternate)
    {
        surface_.on_console_api_alternate_screen(alternate);
        screen_.set_alternate(alternate);
        state_.output.alternate_changed = true;
        surface_.on_console_api_cursor_visibility(state_.cursor().visible);
        surface_.on_console_api_auto_wrap(state_.private_mode_enabled(private_mode::auto_wrap));
    }

  private:
    Surface &surface_;
    screen::screen_buffer &screen_;
    console_state &state_;
    consoleinput::input_channel &input_;
    vtstate::state_applier &applier_;
};

} // namespace corehost::console

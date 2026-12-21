#pragma once

#include "console_surface.hpp"
#include "private_mode_engine.hpp"

#include "libvtparser/vt_parser.hpp"
#include "libvtstate/apply.hpp"
#include "libvtstate/vtstate.hpp"
#include "utility/raw_buffer.hpp"

#include <cassert>
#include <cstddef>
#include <string_view>

namespace corehost::console
{

// Shared output-side VT processing for console API VTP writes and kernel raw
// output. The processor owns the parser and its raw buffer, applies each result
// locally, and then lets the Surface commit the raw sequence to its terminal
// while absorbing the corresponding local output delta.
template <typename Surface>
class vt_output_processor
{
  public:
    vt_output_processor(Surface &surface, screen::screen_buffer &screen, console_state &state,
                        consoleinput::input_channel &input) noexcept
        : surface_{surface}, screen_{screen}, state_{state}, input_{input},
          mode_engine_{surface_, screen_, state_, input_, applier_}, parser_{raw_}
    {
        parser_.set_charset_shifts(true);
    }

    vt_output_processor(const vt_output_processor &) = delete;
    vt_output_processor &operator=(const vt_output_processor &) = delete;

    [[nodiscard]] vtstate::state_applier &applier() noexcept
    {
        return applier_;
    }

    [[nodiscard]] private_mode_engine<Surface> &mode_engine() noexcept
    {
        return mode_engine_;
    }

    std::size_t parse(std::u16string_view input) noexcept
    {
        const auto size = input.size();
        auto remaining = input;
        bool batch_started = false;
        while (!remaining.empty())
        {
            parser_.set_ansi_mode(state_.private_mode_enabled(private_mode::ansi));
            const auto result = parser_.parse(remaining);
            remaining.remove_prefix(result.consumed);
            if (result.id == vtparser::vt_message_id::continue_)
            {
                if (result.consumed != 0)
                {
                    if (!batch_started)
                    {
                        surface_.begin_application_vt();
                        batch_started = true;
                    }
                    assert(!result.raw_output.empty());
                    surface_.commit_application_vt(result, true);
                }
                break;
            }
            if (!batch_started)
            {
                surface_.begin_application_vt();
                batch_started = true;
            }

            bool understood = true;
            if (result.id == vtparser::vt_message_id::private_mode)
            {
                understood = mode_engine_.apply_application(result);
            }
            else if (!Surface::owns_terminal_queries &&
                     (result.id == vtparser::vt_message_id::kitty_keyboard ||
                      result.id == vtparser::vt_message_id::show_desktop_notification))
            {
                // ConPTY forwards the sequence to the outer terminal, which owns
                // the keyboard negotiation and notification policy.
            }
            else if (!handle_terminal_query(surface_, result, state_, screen_, input_))
            {
                if ((result.id == vtparser::vt_message_id::apc_sequence ||
                     result.id == vtparser::vt_message_id::dcs_sequence) &&
                    applier_.apply_image(result.raw_sequence, screen_, state_))
                {
                    // Image placement is a local semantic already modeled above.
                }
                else
                {
                    understood = vtstate::apply(result.id, result.message, screen_, state_, applier_);
                }
            }
            assert(!result.raw_output.empty());
            surface_.commit_application_vt(result, understood);
            if (parser_.sequence_pending())
            {
                // A C0 control was executed while the surrounding sequence is
                // still open. Keep the parser state and raw bytes for the
                // remaining sequence characters.
                parser_.clear_message();
            }
            else
            {
                parser_.reset();
            }
        }
        if (batch_started)
        {
            surface_.end_application_vt();
        }
        return size;
    }

  private:
    Surface &surface_;
    screen::screen_buffer &screen_;
    console_state &state_;
    consoleinput::input_channel &input_;
    vtstate::state_applier applier_;
    private_mode_engine<Surface> mode_engine_;
    utility::raw_u16buffer raw_;
    vtparser::vt_parser<vtparser::vt_direction::output> parser_;
};

} // namespace corehost::console

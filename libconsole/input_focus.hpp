#pragma once

#include "console_state.hpp"
#include "input.hpp"

#include <cassert>
#include <string_view>

namespace corehost::consoleinput
{

// Focus input has two independent delivery forms:
//   - non-VT input mode: a FOCUS_EVENT input record (mode 1004 is irrelevant);
//   - VT input mode: CSI I/O text only when mode 1004 is enabled.
// Host window focus notifications and ConPTY terminal focus sequences must use
// the same rule.
enum class focus_input_delivery : std::uint8_t
{
    none,
    focus_event,
    vt_sequence,
};

[[nodiscard]] inline focus_input_delivery focus_input_delivery_for(const console::console_state &state) noexcept
{
    if ((state.input_mode & 0x0200) == 0)
    {
        return focus_input_delivery::focus_event;
    }
    return state.private_mode_enabled(console::private_mode::focus_events) ? focus_input_delivery::vt_sequence
                                                                           : focus_input_delivery::none;
}

template <typename InputChannel>
void push_focus_input(InputChannel &input, const console::console_state &state, bool focused,
                      std::u16string_view vt_sequence)
{
    switch (focus_input_delivery_for(state))
    {
    case focus_input_delivery::focus_event:
        input.push(input_event{focus_event{.focused = focused}});
        break;
    case focus_input_delivery::vt_sequence:
        assert(!vt_sequence.empty());
        input.push(input_event{utility::raw_u16string{vt_sequence}});
        break;
    case focus_input_delivery::none:
        break;
    }
}

} // namespace corehost::consoleinput

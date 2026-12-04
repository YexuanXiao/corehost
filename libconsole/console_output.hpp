#pragma once

#include "console_state.hpp"
#include "screen_buffer.hpp"

#include <cstddef>

namespace corehost::console
{

// Neutral view consumed by an output sink on the kernel thread. It references
// live console state only for the duration of publish(); sinks must copy what
// they need before returning.
struct console_output
{
    screen::screen_buffer *screen{};
    console::console_state *state{};
    std::size_t scroll_lines{};
    bool alternate_changed{};
    bool viewport_changed{};
    bool damage{};
    bool cursor_changed{};
    bool cursor_attributes_changed{};
};

// 本次 drain 是否产生了需要对外发布的变化。sink 与渲染器的唤醒判据都用它，
// 避免各处重复写同一串条件。
[[nodiscard]] inline bool output_changed(const console_output &output) noexcept
{
    return output.scroll_lines != 0 || output.alternate_changed || output.viewport_changed || output.damage ||
           output.cursor_changed || output.cursor_attributes_changed;
}

} // namespace corehost::console

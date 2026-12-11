#pragma once

#include "libconsolestate/console_state.hpp"
#include "libscreen/screen_buffer.hpp"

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
    // 本帧 DEC private mode 的最终值可能变了。具体哪几个模式、变成什么，
    // 由载体拿 console_state::private_modes 与自己的上次快照比较得出。
    bool private_modes_changed{};
    // 控制台标题变化。VT 载体用 OSC 0 通知宿主；窗口载体直接改窗口标题。
    bool title_changed{};
    // 滚动历史被清空。VT 载体发 CSI 3 J，窗口载体直接刷新列表。
    bool scrollback_cleared{};
};

// 本次 drain 是否产生了需要对外发布的变化。sink 与渲染器的唤醒判据都用它，
// 避免各处重复写同一串条件。只有标题/私有模式的帧也必须发布。
[[nodiscard]] inline bool output_changed(const console_output &output) noexcept
{
    return output.scroll_lines != 0 || output.alternate_changed || output.viewport_changed || output.damage ||
           output.cursor_changed || output.cursor_attributes_changed || output.title_changed ||
           output.scrollback_cleared || output.private_modes_changed;
}

} // namespace corehost::console

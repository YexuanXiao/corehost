#pragma once

#include <cstdint>

namespace corehost::console
{

// 输出侧的一次性增量：屏幕/光标/标题/历史/私有模式在这一帧里发生了什么。
// 它随控制台状态存在（写侧在状态变更处置位），由当前的输出载体一帧一次取走：
// VT 载体转成字节，窗口载体转成渲染输入，静默载体丢弃。
// 取走语义是"消费"：同一个增量不能被两条载体各发一次。
//
// 这里只记"变了没有"，不记"变了几次、按什么顺序变"。私有模式的最终值在
// console_state::private_modes 里；VT 载体自己保存上一次发给宿主的快照，
// 每帧比较后只发最终值。这样同一帧内来回翻转多次也只发一次（或完全不发），
// 既不需要逐次日志，也不会让状态层持有 IO 队列。
class output_state
{
  public:
    // 活动屏切换（SetConsoleActiveScreenBuffer / 备用屏）。载体需要整帧重绘。
    bool alternate_changed : 1 {};
    bool title_changed : 1 {};
    bool scrollback_cleared : 1 {};
    bool window_visibility_changed : 1 {};
    bool cursor_changed : 1 {};
    bool cursor_attributes_changed : 1 {true};
    bool viewport_changed : 1 {};
    // DEC private mode 的最终值可能变了；消费方按快照比较得出差值。
    bool private_modes_changed : 1 {};

    [[nodiscard]] bool take_private_modes_changed() noexcept
    {
        const auto changed = private_modes_changed;
        private_modes_changed = false;
        return changed;
    }

    [[nodiscard]] bool take_cursor_changed() noexcept
    {
        const auto changed = cursor_changed;
        cursor_changed = false;
        return changed;
    }

    [[nodiscard]] bool take_cursor_attributes_changed() noexcept
    {
        const auto changed = cursor_attributes_changed;
        cursor_attributes_changed = false;
        return changed;
    }

    [[nodiscard]] bool take_viewport_changed() noexcept
    {
        const auto changed = viewport_changed;
        viewport_changed = false;
        return changed;
    }

    [[nodiscard]] bool take_scrollback_cleared() noexcept
    {
        const auto cleared = scrollback_cleared;
        scrollback_cleared = false;
        return cleared;
    }

    [[nodiscard]] bool take_window_visibility_changed() noexcept
    {
        const auto changed = window_visibility_changed;
        window_visibility_changed = false;
        return changed;
    }

    [[nodiscard]] bool take_title_changed() noexcept
    {
        const auto changed = title_changed;
        title_changed = false;
        return changed;
    }
};

static_assert(sizeof(output_state) == 1, "output_state flags must stay packed");

} // namespace corehost::console

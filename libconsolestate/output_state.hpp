#pragma once

#include <cstdint>

namespace corehost::console
{

// 输出侧的一次性增量：屏幕/光标/标题/历史/窗口可见性在这一帧里发生了什么。
// 它随控制台状态存在（写侧在状态变更处置位），由当前的输出载体一帧一次取走：
// VT 载体转成字节，窗口载体转成渲染输入，静默载体丢弃。
// 取走语义是"消费"：同一个增量不能被两条载体各发一次。
//
// 私有模式、光标形状和查询由应用 VT 逐序列转发/应答，不在这里做最终值同步。
class output_state
{
  public:
    // 活动屏切换（SetConsoleActiveScreenBuffer / 备用屏）。载体需要整帧重绘。
    bool alternate_changed : 1 {};
    bool title_changed : 1 {};
    bool cwd_changed : 1 {};
    bool clipboard_write : 1 {};
    bool clipboard_read : 1 {};
    bool notification_changed : 1 {};
    bool scrollback_cleared : 1 {};
    bool window_visibility_changed : 1 {};
    bool cursor_changed : 1 {};
    bool viewport_changed : 1 {};
    bool bell_changed : 1 {};

    [[nodiscard]] bool take_bell_changed() noexcept
    {
        const auto changed = bell_changed;
        bell_changed = false;
        return changed;
    }

    [[nodiscard]] bool take_cursor_changed() noexcept
    {
        const auto changed = cursor_changed;
        cursor_changed = false;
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

    [[nodiscard]] bool take_cwd_changed() noexcept
    {
        const auto changed = cwd_changed;
        cwd_changed = false;
        return changed;
    }

    [[nodiscard]] bool take_clipboard_write() noexcept
    {
        const auto pending = clipboard_write;
        clipboard_write = false;
        return pending;
    }

    [[nodiscard]] bool take_clipboard_read() noexcept
    {
        const auto pending = clipboard_read;
        clipboard_read = false;
        return pending;
    }

    [[nodiscard]] bool take_notification_changed() noexcept
    {
        const auto pending = notification_changed;
        notification_changed = false;
        return pending;
    }
};

static_assert(sizeof(output_state) == 2, "output_state flags must stay packed");

} // namespace corehost::console

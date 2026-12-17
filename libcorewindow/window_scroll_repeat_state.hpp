#pragma once

#include <Windows.h>

namespace corehost::window
{
// Owns the scrollbar repeat action and its timer state. The app supplies the
// window handle for timer registration and consumes the action that is due.
class window_scroll_repeat_state
{
  public:
    enum class action
    {
        none,
        line_up,
        line_down,
        page_up,
        page_down,
    };

    void start(action value, HWND window) noexcept
    {
        action_ = value;
        started_ = ::GetTickCount64();
        if (timer_ == 0)
        {
            timer_ = ::SetTimer(window, 1, 80, nullptr);
        }
    }

    void stop(HWND window) noexcept
    {
        action_ = action::none;
        if (timer_ != 0)
        {
            (void)::KillTimer(window, timer_);
            timer_ = 0;
        }
    }

    [[nodiscard]] action due_action(bool alternate_active) const noexcept
    {
        if (action_ == action::none || alternate_active || ::GetTickCount64() - started_ < 400)
        {
            return action::none;
        }
        return action_;
    }

  private:
    action action_{action::none};
    UINT_PTR timer_{};
    ULONGLONG started_{};
};
} // namespace corehost::window

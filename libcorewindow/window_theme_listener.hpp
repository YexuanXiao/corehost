#pragma once

#include "common/utility/log.hpp"

#include <Windows.h>
#include <winrt/base.h>
#include "winrt/WindowsUdk.UI.Themes.h"

#include <atomic>
#include <cstdint>
#include <type_traits>

namespace corehost::window
{
// Owns the application visual-theme subscription and the last published
// theme value. The source supplies the target window and message number; this
// state only updates its own subscription/value and publishes theme changes.
class window_theme_listener
{
  public:
    [[nodiscard]] winrt::WindowsUdk::UI::Themes::VisualTheme current() const noexcept
    {
        return theme_.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool listening() const noexcept
    {
        return static_cast<bool>(token_);
    }

    void start(HWND window, UINT changed_message)
    {
        using winrt::WindowsUdk::UI::Themes::AppVisualTheme;
        using winrt::WindowsUdk::UI::Themes::VisualTheme;
        (void)update(AppVisualTheme::Current());
        token_ = AppVisualTheme::Changed([this, window, changed_message](VisualTheme theme) {
            if (update(theme))
            {
                notify(window, changed_message, theme);
            }
        });
        (void)update(AppVisualTheme::Current());
        LOG2("app theme listener theme=%d", static_cast<int>(theme_.load(std::memory_order_relaxed)));
    }

    void stop() noexcept
    {
        if (!token_)
        {
            return;
        }
        winrt::WindowsUdk::UI::Themes::AppVisualTheme::Changed(token_);
        token_ = {};
    }

  private:
    [[nodiscard]] bool update(winrt::WindowsUdk::UI::Themes::VisualTheme theme) noexcept
    {
        return theme_.exchange(theme, std::memory_order_acq_rel) != theme;
    }

    static void notify(HWND window, UINT changed_message, winrt::WindowsUdk::UI::Themes::VisualTheme theme) noexcept
    {
        (void)::PostMessageW(
            window, changed_message,
            static_cast<WPARAM>(static_cast<std::underlying_type_t<winrt::WindowsUdk::UI::Themes::VisualTheme>>(theme)),
            0);
    }

    std::atomic<winrt::WindowsUdk::UI::Themes::VisualTheme> theme_{winrt::WindowsUdk::UI::Themes::VisualTheme::Dark};
    winrt::event_token token_{};
};
} // namespace corehost::window

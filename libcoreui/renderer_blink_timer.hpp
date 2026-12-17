#pragma once

#include "renderer_frame_state.hpp"
#include "libconfig/config.hpp"
#include "libinterop/render_geometry.hpp"

#include <Windows.h>

#include <algorithm>
#include <cstdint>

namespace corehost::window
{
// Owns only the blink phase origin. It computes blink phase and wait timeout;
// config, frame state and content blink state are external parameters, never stored.
class renderer_blink_timer
{
  public:
    renderer_blink_timer() = default;
    renderer_blink_timer(const renderer_blink_timer &) = delete;
    renderer_blink_timer &operator=(const renderer_blink_timer &) = delete;

    void update_on_frame(const config::corehost_config &config, bool cursor_changed, bool focus_changed, bool focused,
                         bool &cursor_blink_on, bool &text_blink_on) noexcept
    {
        const auto now = ::GetTickCount64();
        const auto interval = std::max<std::uint64_t>(1, config.cursor.blink_rate);
        if (cursor_changed || focus_changed || origin_ == 0)
        {
            origin_ = now;
        }
        const auto cursor_phase = (now - origin_) / interval;
        cursor_blink_on = !config.cursor.blink || config.cursor.blink_rate == 0 || (focused && (cursor_phase % 2 == 0));
        text_blink_on =
            !config.text.blink_enable || config.cursor.blink_rate == 0 || (focused && ((now / interval) % 2 == 0));
    }

    [[nodiscard]] DWORD wait_timeout(const config::corehost_config &config, const renderer_frame_state &frame_state,
                                     bool has_blinking_text, interop::scroll_render scroll_pixels,
                                     bool composition_active) const noexcept
    {
        DWORD timeout = INFINITE;
        const auto now = ::GetTickCount64();
        if (config.text.blink_enable && config.cursor.blink_rate != 0 && has_blinking_text && frame_state.focused() &&
            !config.accessibility.reduce_motion)
        {
            const auto interval = std::max<std::uint64_t>(1, config.cursor.blink_rate);
            const auto phase = static_cast<DWORD>(now % interval);
            timeout = std::min<DWORD>(timeout, static_cast<DWORD>(interval - phase));
        }
        const auto &cursor = frame_state.cursor_appearance();
        if (config.cursor.blink && config.cursor.blink_rate != 0 && !config.accessibility.reduce_motion &&
            frame_state.focused() && cursor.visible && cursor.blinking && !composition_active && scroll_pixels == 0.0)
        {
            const auto interval = std::max<std::uint64_t>(1, config.cursor.blink_rate);
            const auto origin = origin_ == 0 ? now : origin_;
            const auto phase = static_cast<DWORD>((now - origin) % interval);
            timeout = std::min<DWORD>(timeout, static_cast<DWORD>(interval - phase));
        }
        return timeout;
    }

    void clear() noexcept
    {
        origin_ = 0;
    }

  private:
    std::uint64_t origin_{};
};
} // namespace corehost::window

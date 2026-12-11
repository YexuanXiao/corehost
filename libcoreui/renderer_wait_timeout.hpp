#pragma once

#include "libconfig/config.hpp"
#include "libscreen/screen_buffer.hpp"

#include <Windows.h>

#include <algorithm>
#include <cstdint>

namespace corehost::window::renderer_wait
{
inline DWORD blink_timeout(const config::corehost_config &config, bool has_blinking_text, bool focused,
                           const corehost::console::cursor_state &cursor, bool is_scrolling,
                           std::uint64_t cursor_blink_origin = 0) noexcept
{
    DWORD timeout = INFINITE;
    const auto now = ::GetTickCount64();
    if (config.text.blink_enable && config.cursor.blink_rate != 0 && has_blinking_text && focused &&
        !config.accessibility.reduce_motion)
    {
        const auto interval = std::max<std::uint64_t>(1, config.cursor.blink_rate);
        const auto phase = static_cast<DWORD>(now % interval);
        timeout = std::min<DWORD>(timeout, static_cast<DWORD>(interval - phase));
    }
    if (config.cursor.blink && config.cursor.blink_rate != 0 && !config.accessibility.reduce_motion && focused &&
        cursor.visible && cursor.blinking && !is_scrolling)
    {
        const auto interval = std::max<std::uint64_t>(1, config.cursor.blink_rate);
        const auto origin = cursor_blink_origin == 0 ? now : cursor_blink_origin;
        const auto phase = static_cast<DWORD>((now - origin) % interval);
        timeout = std::min<DWORD>(timeout, static_cast<DWORD>(interval - phase));
    }
    return timeout;
}
} // namespace corehost::window::renderer_wait

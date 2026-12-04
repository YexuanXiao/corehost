#pragma once

#include "config.hpp"
#include "screen_buffer.hpp"

#include <Windows.h>

#include <algorithm>
#include <cstdint>

namespace corehost::window::renderer_wait
{
inline DWORD blink_timeout(const config::corehost_config &config, bool has_blinking_text, bool focused,
                           const corehost::console::cursor_state &cursor, bool is_scrolling) noexcept
{
    DWORD timeout = INFINITE;
    if (config.text.blink_enable && config.cursor.blink_rate != 0 && has_blinking_text && focused &&
        !config.accessibility.reduce_motion)
    {
        const auto interval = std::max<std::uint64_t>(1, config.cursor.blink_rate);
        const auto phase = static_cast<DWORD>(::GetTickCount64() % interval);
        timeout = std::min<DWORD>(timeout, static_cast<DWORD>(interval - phase));
    }
    if (config.cursor.blink && config.cursor.blink_rate != 0 && !config.accessibility.reduce_motion && focused &&
        cursor.visible && cursor.blinking && !is_scrolling)
    {
        const auto interval = std::max<std::uint64_t>(1, config.cursor.blink_rate);
        const auto phase = static_cast<DWORD>(::GetTickCount64() % interval);
        timeout = std::min<DWORD>(timeout, static_cast<DWORD>(interval - phase));
    }
    return timeout;
}
} // namespace corehost::window::renderer_wait

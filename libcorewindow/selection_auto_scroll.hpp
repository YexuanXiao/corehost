#pragma once

#include "libinterop/window_geometry.hpp"

#include <algorithm>
#include <cstdint>

namespace corehost::window
{
enum class selection_auto_scroll_direction : std::uint8_t
{
    none,
    up,
    down,
};

// The edge zone is measured from the client top/bottom in rows. A pointer
// outside the client is treated as being beyond that edge, which matters while
// the mouse is captured during a drag.
[[nodiscard]] inline selection_auto_scroll_direction selection_auto_scroll_at(interop::window_offset y,
                                                                              interop::window_dimension client_height,
                                                                              float cell_height,
                                                                              std::uint32_t edge_rows) noexcept
{
    if (edge_rows == 0 || client_height <= 0 || cell_height <= 0.0f)
    {
        return selection_auto_scroll_direction::none;
    }

    if (y < 0)
    {
        return selection_auto_scroll_direction::up;
    }
    if (y >= client_height)
    {
        return selection_auto_scroll_direction::down;
    }

    // Cap at half the viewport so the top and bottom bands cannot overlap.
    // Values larger than the viewport are configuration errors, but must not
    // invert the direction decision.
    const auto edge = std::min(static_cast<double>(client_height) / 2.0,
                               static_cast<double>(edge_rows) * static_cast<double>(cell_height));
    const auto position = static_cast<double>(y);
    if (position < edge)
    {
        return selection_auto_scroll_direction::up;
    }
    if (position >= static_cast<double>(client_height) - edge)
    {
        return selection_auto_scroll_direction::down;
    }
    return selection_auto_scroll_direction::none;
}
} // namespace corehost::window

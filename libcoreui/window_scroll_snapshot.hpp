#pragma once

#include "libinterop/render_geometry.hpp"
#include "libinterop/virtual_geometry.hpp"

#include <cassert>

namespace corehost::window
{

// Physical-pixel snapshot of UI-owned scroll state consumed by the renderer.
// The UI state is DIP; window_render_model::renderer_scroll_snapshot() performs
// the one DIP→physical conversion at the provider boundary.
struct window_scroll_snapshot
{
    interop::scroll_render pixels{};
    interop::history_row_count history{};
    interop::virtual_row_index current_row{};
    int arrow_pressed{-1};
    interop::scroll_render row_height{};

    [[nodiscard]] interop::scroll_render view_top() const noexcept
    {
        assert(row_height > 0.0);
        return static_cast<interop::scroll_render>(history) - pixels / row_height;
    }

    [[nodiscard]] bool operator==(const window_scroll_snapshot &) const noexcept = default;
};

} // namespace corehost::window

#pragma once

#include "libinterop/render_geometry.hpp"
#include "libinterop/virtual_geometry.hpp"

namespace corehost::window
{

// Physical-pixel snapshot of UI-owned scroll state consumed by the renderer.
// The UI state is DIP; window_render_model::renderer_scroll_snapshot(F, history)
// performs the one DIP→physical conversion at the provider boundary. The
// derived view top and row windows are computed by
// libinterop/window_geometry_calculations.hpp, not by methods on this struct.
struct window_scroll_snapshot
{
    interop::scroll_render pixels{};
    interop::history_row_count history{};
    // Screen-authoritative F passed through unchanged. It is not derived from
    // pixels, so renderer consumers never re-create the old candidate-F path.
    interop::history_row_count history_lock_top{};
    interop::scroll_render residual{};
    int arrow_pressed{-1};
    interop::scroll_render row_height{};
    bool k_active{};

    [[nodiscard]] bool operator==(const window_scroll_snapshot &) const noexcept = default;
};

} // namespace corehost::window

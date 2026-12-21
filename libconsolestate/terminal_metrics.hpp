#pragma once

#include "libinterop/window_geometry.hpp"

namespace corehost::console
{

// Renderer-published cell geometry used by XTWINOPS queries. Rows and columns
// remain owned by screen_buffer; this snapshot only carries the cell pixels.
struct terminal_metrics
{
    interop::window_dimension cell_width_px{};
    interop::window_dimension cell_height_px{};

    [[nodiscard]] constexpr bool valid() const noexcept
    {
        return cell_width_px > 0 && cell_height_px > 0;
    }

    friend constexpr bool operator==(const terminal_metrics &, const terminal_metrics &) noexcept = default;
};

} // namespace corehost::console

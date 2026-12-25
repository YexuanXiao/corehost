#pragma once

#include "libinterop/cell_geometry.hpp"
#include "libinterop/render_geometry.hpp"
#include "libinterop/window_geometry.hpp"
#include "libinterop/window_geometry_calculations.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>

namespace corehost::window
{
// Content surfaces are anchored to the current column bucket, not the raw
// client width. A bucket covers every client width that still produces the
// same column count, so sub-cell width changes only move the composition clip
// and scrollbar; they do not rebuild the content surface.
[[nodiscard]] inline interop::window_dimension content_surface_width_for_columns(interop::column_count columns,
                                                                                 interop::render cell_advance,
                                                                                 interop::render bar_width) noexcept
{
    assert(columns != 0);
    const auto cover = std::ceil(static_cast<double>(
        interop::client_width_for_columns(static_cast<std::uint32_t>(columns) + 1U, cell_advance, bar_width)));
    assert(cover > 0.0);
    return static_cast<interop::window_dimension>(
        std::min(cover, static_cast<double>(std::numeric_limits<interop::window_dimension>::max())));
}
} // namespace corehost::window

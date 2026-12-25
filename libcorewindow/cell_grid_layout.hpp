#pragma once

#include "libinterop/cell_geometry.hpp"
#include "libinterop/render_geometry.hpp"
#include "libinterop/window_geometry_calculations.hpp"

#include <algorithm>
#include <cstddef>

namespace corehost::window
{
using cell_coordinate = interop::cell_position;

// UI-side cell grid geometry for hit testing and cell-coordinate mapping. The
// cross-module grid extent and client inverse are computed by
// libinterop/window_geometry_calculations.hpp; this wrapper only adds the
// UI-local cell coordinate mapping.
class cell_grid_layout
{
  public:
    static cell_grid_layout make(interop::render advance, interop::render line_height, interop::render content_width,
                                 interop::render content_height) noexcept
    {
        cell_grid_layout result;
        result.cell_width_ = advance;
        result.cell_height_ = line_height;
        result.columns_ = interop::grid_columns(content_width, result.cell_width_);
        result.rows_ = interop::grid_rows(content_height, result.cell_height_);
        return result;
    }

    [[nodiscard]] interop::column_count columns() const noexcept
    {
        return columns_;
    }

    [[nodiscard]] interop::row_count rows() const noexcept
    {
        return rows_;
    }

    [[nodiscard]] interop::render cell_width() const noexcept
    {
        return cell_width_;
    }

    [[nodiscard]] interop::render cell_height() const noexcept
    {
        return cell_height_;
    }

    [[nodiscard]] cell_coordinate cell_at(interop::render x, interop::render y) const noexcept
    {
        const auto column = static_cast<interop::column_count>(
            std::min(std::max(0.0f, x) / cell_width_, static_cast<interop::render>(columns_ - 1)));
        const auto row = static_cast<interop::row_count>(
            std::min(std::max(0.0f, y) / cell_height_, static_cast<interop::render>(rows_ - 1)));
        return {static_cast<std::int32_t>(column), static_cast<std::int32_t>(row)};
    }

    [[nodiscard]] interop::render pixel_left(interop::column_count x) const noexcept
    {
        return static_cast<interop::render>(x) * cell_width_;
    }

    [[nodiscard]] interop::render pixel_top(interop::row_count y) const noexcept
    {
        return static_cast<interop::render>(y) * cell_height_;
    }

  private:
    interop::render cell_width_{1.0f};
    interop::render cell_height_{1.0f};
    interop::column_count columns_{1};
    interop::row_count rows_{1};
};

static_assert(sizeof(cell_grid_layout) == 12);
} // namespace corehost::window

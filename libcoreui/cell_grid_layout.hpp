#pragma once

#include "libinterop/cell_geometry.hpp"
#include "libinterop/render_geometry.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <limits>

namespace corehost::window
{
using cell_coordinate = interop::cell_position;

// Shared grid geometry used by both the renderer and the UI thread. All
// pixel-to-cell and cell-extent calculations go through this type so hit
// testing cannot drift from the rendered grid.
class cell_grid_layout
{
  public:
    static cell_grid_layout make(interop::render advance, interop::render line_height, interop::render content_width,
                                 interop::render content_height) noexcept
    {
        cell_grid_layout result;
        result.cell_width_ = advance > 0.0f ? advance : 1.0f;
        result.cell_height_ = line_height > 0.0f ? line_height : 1.0f;
        const auto raw_columns = content_width / result.cell_width_;
        const auto raw_rows = content_height / result.cell_height_;
        assert(raw_columns >= 0.0f &&
               raw_columns <= static_cast<interop::render>(std::numeric_limits<interop::column_count>::max()));
        assert(raw_rows >= 0.0f &&
               raw_rows <= static_cast<interop::render>(std::numeric_limits<interop::row_count>::max()));
        result.columns_ = static_cast<interop::column_count>(raw_columns);
        result.rows_ = static_cast<interop::row_count>(raw_rows);
        result.columns_ = std::max<interop::column_count>(1, result.columns_);
        result.rows_ = std::max<interop::row_count>(1, result.rows_);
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

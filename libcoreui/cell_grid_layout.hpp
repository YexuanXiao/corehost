#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace corehost::window
{
struct cell_coordinate final
{
    std::size_t x{};
    std::size_t y{};
};

// Shared grid geometry used by both the renderer and the UI thread. All
// pixel-to-cell and cell-extent calculations go through this type so hit
// testing cannot drift from the rendered grid.
class cell_grid_layout final
{
  public:
    static cell_grid_layout make(float advance, float line_height, float content_width, float content_height) noexcept
    {
        cell_grid_layout result;
        result.cell_width_ = advance > 0.0f ? advance : 1.0f;
        result.cell_height_ = line_height > 0.0f ? line_height : 1.0f;
        result.columns_ = std::max<std::size_t>(1, static_cast<std::size_t>(content_width / result.cell_width_));
        result.rows_ = std::max<std::size_t>(1, static_cast<std::size_t>(content_height / result.cell_height_));
        return result;
    }

    [[nodiscard]] std::size_t columns() const noexcept
    {
        return columns_;
    }

    [[nodiscard]] std::size_t rows() const noexcept
    {
        return rows_;
    }

    [[nodiscard]] float cell_width() const noexcept
    {
        return cell_width_;
    }

    [[nodiscard]] float cell_height() const noexcept
    {
        return cell_height_;
    }

    [[nodiscard]] cell_coordinate cell_at(float x, float y) const noexcept
    {
        const auto column = static_cast<std::size_t>(std::max(0.0f, x) / cell_width_);
        const auto row = static_cast<std::size_t>(std::max(0.0f, y) / cell_height_);
        return {std::min(column, columns_ - 1), std::min(row, rows_ - 1)};
    }

    [[nodiscard]] float pixel_left(std::size_t x) const noexcept
    {
        return static_cast<float>(x) * cell_width_;
    }

    [[nodiscard]] float pixel_top(std::size_t y) const noexcept
    {
        return static_cast<float>(y) * cell_height_;
    }

  private:
    float cell_width_{1.0f};
    float cell_height_{1.0f};
    std::size_t columns_{1};
    std::size_t rows_{1};
};
} // namespace corehost::window

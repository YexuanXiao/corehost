#pragma once

#include "renderer_quad_cache.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace corehost::window
{
// Owns one quad list per rendered row. Rows are rebuilt independently; the
// cache only concatenates them when the renderer needs a complete frame.
class renderer_row_quad_cache
{
  public:
    void reset(std::size_t rows)
    {
        rows_.resize(rows);
    }

    [[nodiscard]] renderer_quad_cache &prepare(std::size_t y)
    {
        return rows_[y];
    }
    [[nodiscard]] std::size_t size() const noexcept
    {
        return rows_.size();
    }

    void compose(renderer_quad_cache &target) const
    {
        target.begin_frame();
        for (const auto &row : rows_)
        {
            target.append(row);
        }
    }

  private:
    std::vector<renderer_quad_cache> rows_;
};
} // namespace corehost::window

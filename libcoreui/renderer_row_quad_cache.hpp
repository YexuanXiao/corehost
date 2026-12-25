#pragma once

#include "renderer_quad_cache.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

namespace corehost::window
{
// Owns one quad list per rendered row. Rows are rebuilt independently; the
// cache only concatenates them when the renderer needs a complete frame.
class renderer_row_quad_cache
{
  public:
    struct row_layers
    {
        renderer_quad_cache background;
        renderer_quad_cache selection;
        renderer_quad_cache text;
    };

    void reset(interop::row_count rows)
    {
        for (auto &row : rows_)
        {
            clear(row);
        }
        rows_.resize(rows);
    }

    [[nodiscard]] row_layers &prepare(interop::row_count y)
    {
        return rows_[y];
    }
    [[nodiscard]] interop::row_count size() const noexcept
    {
        return static_cast<interop::row_count>(rows_.size());
    }

    void compose(renderer_quad_cache &target) const
    {
        compose_rows(target, 0, static_cast<interop::row_count>(rows_.size()));
    }

    void compose_rows(renderer_quad_cache &target, interop::row_count begin, interop::row_count end) const
    {
        assert(begin <= end && end <= rows_.size());
        target.clear();
        for (interop::row_count y = begin; y < end; ++y)
        {
            append_row(target, y);
        }
    }

    void compose_ranges(renderer_quad_cache &target,
                        std::span<const std::pair<interop::row_count, interop::row_count>> ranges) const
    {
        target.clear();
        for (const auto &[begin, end] : ranges)
        {
            assert(begin <= end && end <= rows_.size());
            for (interop::row_count y = begin; y < end; ++y)
            {
                append_row(target, y);
            }
        }
    }

  private:
    void append_row(renderer_quad_cache &target, interop::row_count y) const
    {
        const auto &row = rows_[y];
        target.append(row.background);
        target.append(row.selection);
        target.append(row.text);
    }

    static void clear(row_layers &row) noexcept
    {
        row.background.clear();
        row.selection.clear();
        row.text.clear();
    }

    std::vector<row_layers> rows_;
};
} // namespace corehost::window

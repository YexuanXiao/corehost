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
    struct row_layers
    {
        renderer_quad_cache background;
        renderer_quad_cache selection;
        renderer_quad_cache text;
    };

    void reset(std::size_t rows)
    {
        for (auto &row : rows_)
        {
            clear(row);
        }
        rows_.resize(rows);
    }

    [[nodiscard]] row_layers &prepare(std::size_t y)
    {
        return rows_[y];
    }
    [[nodiscard]] std::size_t size() const noexcept
    {
        return rows_.size();
    }

    // Reindexes cached rows for a whole-row scroll: new[y] = old[y - delta].
    // Positive delta moves content down, as when scrolling into history.
    void shift_rows(int delta)
    {
        if (delta == 0)
        {
            return;
        }
        const auto count = static_cast<int>(rows_.size());
        if (delta >= count || delta <= -count)
        {
            for (auto &row : rows_)
            {
                clear(row);
            }
            return;
        }
        if (delta > 0)
        {
            for (int y = count - 1; y >= delta; --y)
            {
                rows_[y] = std::move(rows_[y - delta]);
            }
            for (int y = 0; y < delta; ++y)
            {
                clear(rows_[y]);
            }
        }
        else
        {
            const auto amount = -delta;
            for (int y = 0; y < count - amount; ++y)
            {
                rows_[y] = std::move(rows_[y + amount]);
            }
            for (int y = count - amount; y < count; ++y)
            {
                clear(rows_[y]);
            }
        }
    }

    void translate_y(interop::render delta) noexcept
    {
        for (auto &row : rows_)
        {
            row.background.translate_y(delta);
            row.selection.translate_y(delta);
            row.text.translate_y(delta);
        }
    }

    void compose(renderer_quad_cache &target) const
    {
        target.begin_frame();
        for (const auto &row : rows_)
        {
            target.append(row.background);
            target.append(row.selection);
            target.append(row.text);
        }
    }

  private:
    static void clear(row_layers &row) noexcept
    {
        row.background.begin_frame();
        row.selection.begin_frame();
        row.text.begin_frame();
    }

    std::vector<row_layers> rows_;
};
} // namespace corehost::window

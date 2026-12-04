#pragma once

#include "screen_buffer.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <vector>

namespace corehost::window::detail
{
// Applies complete rows. Row snapshots are never split into sub-row ranges.
inline void apply_scrolled_rows(std::vector<screen::cell> &cells, std::size_t columns, std::size_t rows,
                                std::span<const screen::row_block> scroll_rows, screen::grapheme_store &graphemes)
{
    graphemes.clear();
    for (std::size_t y = 0; y < rows; ++y)
    {
        const auto &row = scroll_rows[y];
        const auto count = std::min(columns, row.cells.size());
        for (std::size_t x = 0; x < count; ++x)
        {
            auto value = row.cells[x];
            if (value.has_cluster())
            {
                const auto source = row.graphemes.view(screen::grapheme_store::ref{value.offset(), value.length()});
                if (graphemes.can_append(source.size()))
                {
                    const auto ref = graphemes.append(source);
                    value = value.with_cluster_ref(ref.offset, ref.length);
                }
            }
            cells[y * columns + x] = value;
        }
        for (std::size_t x = count; x < columns; ++x)
        {
            cells[y * columns + x] = screen::cell{};
        }
    }
}

// Copies one updated row into the destination grid. A free function so the
// update loop below needs no capturing closure.
inline void apply_one_row(std::vector<screen::cell> &cells, std::size_t columns, std::size_t rows,
                          std::span<const screen::row_block> updates, screen::grapheme_store &graphemes, std::size_t y)
{
    if (y >= rows || y >= updates.size())
    {
        return;
    }
    const auto &row = updates[y];
    if (row.cells.empty())
    {
        return;
    }
    const auto count = std::min<std::size_t>(columns, row.cells.size());
    for (std::size_t x = 0; x < count; ++x)
    {
        auto value = row.cells[x];
        if (value.has_cluster())
        {
            const auto source = row.graphemes.view(screen::grapheme_store::ref{value.offset(), value.length()});
            if (graphemes.can_append(source.size()))
            {
                const auto ref = graphemes.append(source);
                value = value.with_cluster_ref(ref.offset, ref.length);
            }
        }
        cells[y * columns + x] = value;
    }
}

inline void apply_row_updates(std::vector<screen::cell> &cells, std::size_t columns, std::size_t rows,
                              std::span<const screen::row_block> updates, std::span<const std::size_t> dirty_rows,
                              bool dirty_full, screen::grapheme_store &graphemes)
{
    if (dirty_full || dirty_rows.empty())
    {
        for (std::size_t y = 0; y < rows; ++y)
            apply_one_row(cells, columns, rows, updates, graphemes, y);
    }
    else
    {
        for (const auto y : dirty_rows)
            apply_one_row(cells, columns, rows, updates, graphemes, y);
    }
}
} // namespace corehost::window::detail

#pragma once

#include "libscreen/screen_buffer.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <span>
#include <vector>

namespace corehost::window::detail
{
// Appends a cluster after making room in the renderer-owned store. The store
// is append-only during a single update; compaction is required when it has
// accumulated stale clusters from earlier row snapshots.
inline screen::grapheme_store::ref append_cluster(std::span<screen::cell> cells, screen::grapheme_store &graphemes,
                                                  std::span<const char16_t> cluster)
{
    if (!graphemes.can_append(cluster.size()))
    {
        graphemes.compact(cells);
        assert(graphemes.can_append(cluster.size()));
    }
    return graphemes.append(cluster);
}

inline void compact_graphemes_if_stale(std::span<screen::cell> cells, screen::grapheme_store &graphemes) noexcept
{
    constexpr std::size_t stale_slack = 4096;
    std::size_t live_units = 0;
    for (const auto &value : cells)
    {
        if (value.has_cluster())
        {
            live_units += value.length();
        }
    }
    const auto threshold = std::max(live_units * 2, live_units + stale_slack);
    if (graphemes.size() > threshold)
    {
        graphemes.compact(cells);
    }
}

// Applies complete rows. Row snapshots are never split into sub-row ranges.
inline void apply_scrolled_rows(std::vector<screen::cell> &cells, std::size_t columns, std::size_t rows,
                                std::span<const screen::row_block> scroll_rows, screen::grapheme_store &graphemes)
{
    assert(scroll_rows.size() >= rows);
    graphemes.clear();
    auto cell_view = std::span<screen::cell>{cells};
    for (std::size_t y = 0; y < rows; ++y)
    {
        const auto &row = scroll_rows[y];
        assert(row.cells.size() >= columns);
        for (std::size_t x = 0; x < columns; ++x)
        {
            auto value = row.cells[x];
            if (value.has_cluster())
            {
                const auto source = row.graphemes.view(screen::grapheme_store::ref{value.offset(), value.length()});
                const auto ref = append_cluster(cell_view, graphemes, source);
                value = value.with_cluster_ref(ref.offset, ref.length);
            }
            cells[y * columns + x] = value;
        }
    }
}

// Copies one updated row into the destination grid. A free function so the
// update loop below needs no capturing closure.
inline void apply_one_row(std::span<screen::cell> cells, std::size_t columns, std::size_t rows,
                          std::span<const screen::row_block> updates, screen::grapheme_store &graphemes, std::size_t y)
{
    assert(y < rows);
    assert(y < updates.size());
    const auto &row = updates[y];
    assert(row.cells.size() >= columns);
    for (std::size_t x = 0; x < columns; ++x)
    {
        auto value = row.cells[x];
        if (value.has_cluster())
        {
            const auto source = row.graphemes.view(screen::grapheme_store::ref{value.offset(), value.length()});
            const auto ref = append_cluster(cells, graphemes, source);
            value = value.with_cluster_ref(ref.offset, ref.length);
        }
        cells[y * columns + x] = value;
    }
}

inline void apply_row_updates(std::vector<screen::cell> &cells, std::size_t columns, std::size_t rows,
                              std::span<const screen::row_block> updates,
                              std::span<const interop::row_count> dirty_rows, bool dirty_full,
                              screen::grapheme_store &graphemes)
{
    assert(updates.size() >= rows);
    auto cell_view = std::span<screen::cell>{cells};
    if (dirty_full || dirty_rows.empty())
    {
        for (std::size_t y = 0; y < rows; ++y)
            apply_one_row(cell_view, columns, rows, updates, graphemes, y);
    }
    else
    {
        for (const auto y : dirty_rows)
            apply_one_row(cell_view, columns, rows, updates, graphemes, y);
    }
    compact_graphemes_if_stale(cell_view, graphemes);
}
} // namespace corehost::window::detail

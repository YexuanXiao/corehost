#pragma once

#include "libinterop/text_geometry.hpp"
#include "renderer_row_cache.hpp"
#include "renderer_view.hpp"

#include <cassert>
#include <span>
#include <vector>

namespace corehost::window
{
// Owns the per-column selection span endpoints for one painted row. The
// painter supplies all frame and row mapping inputs and only consumes the
// resulting read-only endpoint span.
class renderer_selection_span_state
{
  public:
    void build(const renderer_view &view, const renderer_row_cache &rows, interop::row_count y,
               interop::column_count columns, interop::row_count window_rows, interop::virtual_row_index window_top,
               interop::row_count window_start_slot);

    [[nodiscard]] std::span<const interop::column_count> ends() const noexcept
    {
        return ends_;
    }

  private:
    [[nodiscard]] interop::column_count find_span_end(const renderer_view &view, const renderer_row_cache &rows,
                                                      interop::column_count x, interop::row_count y,
                                                      interop::virtual_row_index virtual_row,
                                                      interop::column_count columns) const noexcept;

    std::vector<interop::column_count> ends_;
};

inline interop::column_count renderer_selection_span_state::find_span_end(const renderer_view &view,
                                                                          const renderer_row_cache &rows,
                                                                          interop::column_count x, interop::row_count y,
                                                                          interop::virtual_row_index virtual_row,
                                                                          interop::column_count columns) const noexcept
{
    const auto &cell = rows.cell_at(x, y);
    auto end = static_cast<interop::column_count>(x + 1);
    if (cell.width() != screen::cell_width::wide)
    {
        const auto style = cell.style();
        while (end < columns)
        {
            const auto &next = rows.cell_at(end, y);
            if (next.is_continuation() || next.width() == screen::cell_width::wide || next.style() != style ||
                !view.selection_contains(end, virtual_row))
            {
                break;
            }
            ++end;
        }
    }
    return end;
}

inline void renderer_selection_span_state::build(const renderer_view &view, const renderer_row_cache &rows,
                                                 interop::row_count y, interop::column_count columns,
                                                 interop::row_count window_rows, interop::virtual_row_index window_top,
                                                 interop::row_count window_start_slot)
{
    const auto &selection = view.selection();
    if (!selection.active)
    {
        return;
    }
    ends_.assign(columns, 0);
    assert(window_rows != 0);
    const auto virtual_row =
        static_cast<interop::virtual_row_index>(window_top + ((y + window_rows - window_start_slot) % window_rows));
    for (interop::column_count x = 0; x < columns;)
    {
        const auto &cell = rows.cell_at(x, y);
        if (cell.is_continuation() || !view.selection_contains(x, virtual_row))
        {
            ++x;
            continue;
        }
        const auto end = find_span_end(view, rows, x, y, virtual_row, columns);
        ends_[x] = end;
        x = end;
    }
}

} // namespace corehost::window

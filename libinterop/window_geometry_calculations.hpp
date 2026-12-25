#pragma once

#include "libinterop/cell_geometry.hpp"
#include "libinterop/render_geometry.hpp"
#include "libinterop/virtual_geometry.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <limits>

namespace corehost::interop
{

// Integer virtual-row window: [top, top + rows). Used for the UI-owned visible
// window V and the derived scroll window K.
struct row_window
{
    virtual_row_index top{};
    virtual_row_count rows{};

    friend constexpr bool operator==(const row_window &, const row_window &) noexcept = default;
};

inline constexpr double scroll_window_memory_budget_bytes = 64.0 * 1024.0 * 1024.0;
inline constexpr double scroll_window_texture_height_limit = 16000.0;

[[nodiscard]] inline row_count scroll_window_minimum_rows(row_count visible_rows) noexcept
{
    assert(visible_rows != 0);
    assert(visible_rows <= std::numeric_limits<row_count>::max() - 2);
    return static_cast<row_count>(visible_rows + 2);
}

// Shared K_window capacity rule: preferred three viewports plus one row,
// clamped to a guaranteed two-row guard and the caller's retained-row budget.
[[nodiscard]] inline row_count scroll_window_rows(row_count visible_rows, row_count max_rows) noexcept
{
    const auto minimum_rows = scroll_window_minimum_rows(visible_rows);
    const auto effective_max_rows = std::max<row_count>(max_rows, minimum_rows);
    const auto preferred = visible_rows <= (std::numeric_limits<row_count>::max() - 1) / 3
                               ? static_cast<row_count>(visible_rows * 3 + 1)
                               : static_cast<row_count>(std::numeric_limits<row_count>::max());
    return std::clamp<row_count>(preferred, minimum_rows, effective_max_rows);
}

// Shared retained-row budget from client width, visible rows and row height.
// This is used by the renderer ring and by UI consumers deriving K_window.
[[nodiscard]] inline row_count scroll_window_max_rows(row_count visible_rows, double client_width,
                                                      double row_height) noexcept
{
    assert(visible_rows != 0);
    assert(row_height > 0.0);
    const auto row_height_metric = std::max(1.0, row_height);
    const auto minimum_rows = static_cast<double>(scroll_window_minimum_rows(visible_rows));
    const auto maximum_rows = static_cast<double>(std::numeric_limits<row_count>::max());
    const auto bytes_per_row = client_width * 4.0 * 3.0 * row_height_metric;
    const auto budget_rows = static_cast<row_count>(
        std::clamp(scroll_window_memory_budget_bytes / bytes_per_row, minimum_rows, maximum_rows));
    const auto texture_rows = static_cast<row_count>(
        std::clamp(scroll_window_texture_height_limit / row_height_metric, minimum_rows, maximum_rows));
    return std::min(budget_rows, texture_rows);
}

// UI/renderer-derived K window. The capacity is centered on the visible
// window and then clamped to the available row range.
[[nodiscard]] inline row_window scroll_window(row_count visible_rows, row_count max_rows, history_row_count lock_top,
                                              virtual_row_count total_rows) noexcept
{
    assert(visible_rows != 0);
    assert(lock_top == 0 || static_cast<virtual_row_count>(lock_top - 1) <= total_rows);
    const auto capacity = scroll_window_rows(visible_rows, max_rows);
    const auto visible = static_cast<virtual_row_count>(visible_rows);
    const auto baseline = lock_top != 0 ? static_cast<virtual_row_count>(lock_top - 1)
                                        : (total_rows > visible ? total_rows - visible : virtual_row_count{0});
    const auto margin = static_cast<virtual_row_count>((capacity - visible_rows) / 2);
    const auto desired = baseline > margin ? baseline - margin : virtual_row_count{0};
    const auto maximum = total_rows > capacity ? total_rows - capacity : virtual_row_count{0};
    return row_window{static_cast<virtual_row_index>(std::min(desired, maximum)), capacity};
}

// Window cell metrics. The caller supplies values in one unit system; all
// geometry functions are unit-agnostic. Grid counts use render precision, while
// the inverse client-size functions use double so renderer bucket boundaries
// are not lost to float multiplication.
[[nodiscard]] inline render cell_line_height(render ascent, render descent, render line_gap) noexcept
{
    const auto value = ascent + descent + line_gap;
    assert(value > 0.0f);
    return value;
}

[[nodiscard]] inline render content_width_for_client(render client_width, render scrollbar_width) noexcept
{
    assert(client_width >= 0.0f);
    assert(scrollbar_width >= 0.0f);
    return std::max<render>(1.0f, client_width - scrollbar_width);
}

[[nodiscard]] inline column_count grid_columns(render content_width, render cell_advance) noexcept
{
    assert(content_width >= 0.0f);
    assert(cell_advance > 0.0f);
    const auto raw = content_width / cell_advance;
    assert(raw <= static_cast<render>(std::numeric_limits<column_count>::max()));
    return std::max<column_count>(1, static_cast<column_count>(raw));
}

[[nodiscard]] inline row_count grid_rows(render content_height, render line_height) noexcept
{
    assert(content_height >= 0.0f);
    assert(line_height > 0.0f);
    const auto raw = content_height / line_height;
    assert(raw <= static_cast<render>(std::numeric_limits<row_count>::max()));
    return std::max<row_count>(1, static_cast<row_count>(raw));
}

// Inverse of the grid column relation: the client width that exactly holds
// `columns` cells beside the scrollbar. `columns` is deliberately wider than
// column_count because the renderer may ask for the next bucket boundary.
[[nodiscard]] inline double client_width_for_columns(std::uint32_t columns, double cell_advance,
                                                     double scrollbar_width) noexcept
{
    assert(columns != 0);
    assert(cell_advance > 0.0);
    assert(scrollbar_width >= 0.0);
    return static_cast<double>(columns) * cell_advance + scrollbar_width;
}

[[nodiscard]] inline double client_height_for_rows(row_count rows, double line_height) noexcept
{
    assert(rows != 0);
    assert(line_height > 0.0);
    return static_cast<double>(rows) * line_height;
}

[[nodiscard]] inline dip_extent client_extent_for_grid(std::uint32_t columns, row_count rows, render cell_advance,
                                                       render line_height, render scrollbar_width) noexcept
{
    return dip_extent{static_cast<dip>(client_width_for_columns(columns, cell_advance, scrollbar_width)),
                      static_cast<dip>(client_height_for_rows(rows, line_height))};
}

// Total virtual rows seen by scrollbar, K-window, selection and UIA consumers.
[[nodiscard]] inline virtual_row_count scroll_total_rows(history_row_count history, row_count visible_rows) noexcept
{
    assert(history <= std::numeric_limits<virtual_row_count>::max() - visible_rows);
    return static_cast<virtual_row_count>(history) + visible_rows;
}

// F is stored as 0 (free/M) or (top history row + 1). These functions are the
// single conversion between F, residual, the M-relative pixel position, the
// fractional view top and the integer row windows.
[[nodiscard]] inline history_row_count scroll_anchor_top(history_row_count lock_top, history_row_count history) noexcept
{
    assert(lock_top <= history);
    return lock_top == 0 ? history : static_cast<history_row_count>(lock_top - 1);
}

[[nodiscard]] inline scroll_render scroll_pixels(history_row_count lock_top, history_row_count history,
                                                 scroll_render residual, scroll_render row_height) noexcept
{
    assert(row_height > 0.0);
    assert(lock_top <= history);
    assert(residual >= 0.0);
    assert(residual < row_height);
    if (lock_top == 0)
    {
        return residual;
    }
    return static_cast<scroll_render>(history - lock_top + 1) * row_height - residual;
}

[[nodiscard]] inline scroll_render scroll_view_top(history_row_count history, scroll_render pixels,
                                                   scroll_render row_height) noexcept
{
    assert(row_height > 0.0);
    assert(pixels >= 0.0);
    return static_cast<scroll_render>(history) - pixels / row_height;
}

[[nodiscard]] inline scroll_render scroll_row_from_bottom(scroll_render pixels, scroll_render row_height) noexcept
{
    assert(row_height > 0.0);
    assert(pixels >= 0.0);
    return pixels / row_height;
}

[[nodiscard]] inline row_window scroll_visible_window(history_row_count lock_top, history_row_count history,
                                                      row_count visible_rows) noexcept
{
    assert(visible_rows != 0);
    return row_window{to_virtual_row_index(scroll_anchor_top(lock_top, history)), to_virtual_row_count(visible_rows)};
}

[[nodiscard]] inline row_window scroll_display_window(history_row_count lock_top, history_row_count history,
                                                      scroll_render residual, row_count visible_rows) noexcept
{
    assert(visible_rows != 0);
    assert(residual >= 0.0);
    const bool partial = residual > 0.0;
    assert(!partial || lock_top != 0 || history != 0);
    assert(!partial || visible_rows < std::numeric_limits<row_count>::max());
    const auto anchor = scroll_anchor_top(lock_top, history);
    const auto top = lock_top == 0 && partial ? anchor - 1 : anchor;
    return row_window{to_virtual_row_index(top), to_virtual_row_count(visible_rows + (partial ? 1 : 0))};
}

} // namespace corehost::interop

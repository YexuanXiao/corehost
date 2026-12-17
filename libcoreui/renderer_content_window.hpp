#pragma once

#include "libinterop/render_geometry.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace corehost::window
{
// Owns the persistent virtual-row window used by DirectComposition scrolling.
// The window capacity is fixed for a given viewport/metrics. The ring itself is
// implicit modular slot indexing (slot = (virtual_row + slot_shift) % window_rows)
// over fixed-size row arrays and the GPU texture; it is not a deque, because GPU
// rows and DComp clip coordinates must keep stable slot ids while the window
// slides.
class renderer_content_window
{
  public:
    void configure(interop::row_count visible_rows, interop::row_count max_rows, interop::scroll_render row_height)
    {
        assert(visible_rows != 0);
        assert(visible_rows <= std::numeric_limits<interop::row_count>::max() - 2);
        assert(row_height > 0.0);
        visible_rows_ = visible_rows;
        row_height_ = row_height;
        const auto minimum_rows = static_cast<interop::row_count>(visible_rows + 2);
        max_rows_ = std::max<interop::row_count>(max_rows, minimum_rows);
        const auto preferred = visible_rows <= (std::numeric_limits<interop::row_count>::max() - 1) / 3
                                   ? static_cast<interop::row_count>(visible_rows * 3 + 1)
                                   : std::numeric_limits<interop::row_count>::max();
        window_rows_ = std::clamp<interop::row_count>(preferred, minimum_rows, max_rows_);
        margin_rows_ = static_cast<interop::row_count>((window_rows_ - visible_rows_) / 2);
        window_top_ = 0;
        slot_shift_ = 0;
        total_rows_ = visible_rows_;
        view_top_ = static_cast<interop::scroll_render>(visible_rows_);
        offset_px_ = 0;
    }

    // Computes the retained-row budget from client width, visible rows and row
    // height, then configures the ring. Capacity decisions stay in this class.
    void update_on_layout(interop::row_count visible_rows, double client_width, double row_height)
    {
        assert(visible_rows != 0);
        assert(visible_rows <= std::numeric_limits<interop::row_count>::max() - 2);
        assert(row_height > 0.0);
        const auto row_height_metric = std::max(1.0, row_height);
        const auto bytes_per_row = client_width * 4.0 * 3.0 * row_height_metric;
        const auto minimum_rows = static_cast<double>(visible_rows) + 2.0;
        const auto maximum_rows = static_cast<double>(std::numeric_limits<interop::row_count>::max());
        const auto budget_rows = static_cast<interop::row_count>(
            std::clamp((64.0 * 1024.0 * 1024.0) / bytes_per_row, minimum_rows, maximum_rows));
        const auto texture_rows =
            static_cast<interop::row_count>(std::clamp(16000.0 / row_height_metric, minimum_rows, maximum_rows));
        configure(visible_rows, std::min<interop::row_count>(budget_rows, texture_rows), row_height_metric);
    }

    void set_total_rows(interop::virtual_row_count total_rows) noexcept
    {
        assert(total_rows >= visible_rows_);
        total_rows_ = total_rows;
    }

    [[nodiscard]] interop::row_count visible_rows() const noexcept
    {
        return visible_rows_;
    }
    [[nodiscard]] interop::row_count window_rows() const noexcept
    {
        return window_rows_;
    }
    [[nodiscard]] interop::virtual_row_index window_top() const noexcept
    {
        return window_top_;
    }

    // History trims shift every virtual row index down. Keeping the physical
    // ring slot stable is equivalent to adding the same offset to the slot
    // mapping; no row data needs to be copied for the shift itself.
    [[nodiscard]] interop::row_count slot_shift() const noexcept
    {
        return slot_shift_;
    }

    [[nodiscard]] interop::row_count start_slot() const noexcept
    {
        return window_rows_ == 0
                   ? 0
                   : static_cast<interop::row_count>((window_top_ % window_rows_ + slot_shift_) % window_rows_);
    }

    [[nodiscard]] interop::row_count slot_for_virtual(interop::virtual_row_index virtual_row) const noexcept
    {
        assert(window_rows_ != 0);
        return static_cast<interop::row_count>((virtual_row % window_rows_ + slot_shift_) % window_rows_);
    }

    void note_history_trim(interop::history_row_count count) noexcept
    {
        if (window_rows_ != 0)
        {
            slot_shift_ = static_cast<interop::row_count>((slot_shift_ + count % window_rows_) % window_rows_);
        }
    }

    void reset_slot_shift() noexcept
    {
        slot_shift_ = 0;
    }
    [[nodiscard]] interop::row_count margin_rows() const noexcept
    {
        return margin_rows_;
    }
    [[nodiscard]] interop::row_count safe_slide_chunk(interop::row_count cap) const noexcept
    {
        const auto trailing_margin =
            window_rows_ > visible_rows_ + margin_rows_ ? window_rows_ - visible_rows_ - margin_rows_ : 0;
        const auto safe = std::max<interop::row_count>(1, trailing_margin / 2);
        return std::min(cap, safe);
    }

    [[nodiscard]] interop::scroll_render row_height() const noexcept
    {
        return row_height_;
    }
    [[nodiscard]] interop::texture_dimension surface_height_px() const noexcept
    {
        return static_cast<interop::texture_dimension>(
                   std::ceil(static_cast<interop::scroll_render>(window_rows_) * row_height_)) +
               2;
    }

    [[nodiscard]] interop::virtual_row_index max_window_top() const noexcept
    {
        return total_rows_ > window_rows_ ? static_cast<interop::virtual_row_index>(total_rows_ - window_rows_ + 1) : 0;
    }

    [[nodiscard]] static interop::virtual_row_index row_for_view_top(interop::scroll_render view_top) noexcept
    {
        assert(view_top >= 0.0);
        return static_cast<interop::virtual_row_index>(std::floor(view_top));
    }

    // Updates viewport metrics. Does not alter window_top_: a scroll within the
    // already-retained window must not cause a content rebuild.
    void locate(interop::scroll_render view_top) noexcept
    {
        assert(view_top >= 0.0);
        view_top_ = view_top;
        offset_px_ = static_cast<std::int32_t>(
            std::ceil((view_top - static_cast<interop::scroll_render>(window_top_)) * row_height_));
        covered_ = is_covered(view_top);
        needs_rebase_ = !covered_;
    }

    [[nodiscard]] bool covered() const noexcept
    {
        return covered_;
    }
    [[nodiscard]] bool needs_rebase() const noexcept
    {
        return needs_rebase_;
    }
    [[nodiscard]] std::int32_t offset_px() const noexcept
    {
        return offset_px_;
    }
    [[nodiscard]] interop::scroll_render view_top() const noexcept
    {
        return view_top_;
    }

    // Chooses a new window around view_top. Returns true when the persistent
    // window origin changed.
    bool rebase(interop::scroll_render view_top) noexcept
    {
        const auto first = row_for_view_top(view_top);
        const auto candidate = first > margin_rows_ ? first - margin_rows_ : 0;
        const auto clamp_top = std::min(candidate, max_window_top());
        const bool changed = clamp_top != window_top_;
        window_top_ = clamp_top;
        locate(view_top);
        assert(covered_);
        return changed;
    }

    // Slides a ring-mapped window so it stays centered around the viewport.
    // The returned delta is the number of rows added at the leading edge and
    // evicted at the trailing edge. The ring slot of every retained virtual row
    // does not change.
    [[nodiscard]] std::ptrdiff_t slide(interop::scroll_render view_top, interop::row_count alignment = 1) noexcept
    {
        const auto first = row_for_view_top(view_top);
        auto desired = std::min(first > margin_rows_ ? first - margin_rows_ : 0, max_window_top());
        const auto maximum = max_window_top();
        if (alignment > 1 && desired < maximum)
        {
            desired = (desired / alignment) * alignment;
        }
        const auto delta = static_cast<std::ptrdiff_t>(desired) - static_cast<std::ptrdiff_t>(window_top_);
        window_top_ = desired;
        locate(view_top);
        needs_rebase_ = false;
        assert(covered_);
        return delta;
    }

    // Recomputes the window origin when history/viewport size changes. This is
    // used after history truncation or a resize, where previously cached rows
    // are no longer valid even if the numeric top happens to match.
    void reset_window_for(interop::virtual_row_count total_rows, interop::scroll_render view_top) noexcept
    {
        total_rows_ = total_rows;
        slot_shift_ = 0;
        const auto first = row_for_view_top(view_top);
        const auto candidate = first > margin_rows_ ? first - margin_rows_ : 0;
        window_top_ = std::min(candidate, max_window_top());
        locate(view_top);
        assert(covered_);
    }

    [[nodiscard]] bool is_covered(interop::scroll_render view_top) const noexcept
    {
        const auto first = std::floor(view_top);
        const auto last = std::ceil(view_top + static_cast<interop::scroll_render>(visible_rows_));
        return first >= static_cast<interop::scroll_render>(window_top_) &&
               last + 1.0 <= static_cast<interop::scroll_render>(window_top_ + window_rows_);
    }

    [[nodiscard]] bool row_in_window(interop::virtual_row_index virtual_row) const noexcept
    {
        return virtual_row >= window_top_ && virtual_row - window_top_ < window_rows_;
    }

    [[nodiscard]] interop::row_count slot_of_row(interop::virtual_row_index virtual_row) const noexcept
    {
        assert(row_in_window(virtual_row));
        return static_cast<interop::row_count>(virtual_row - window_top_);
    }

  private:
    interop::row_count visible_rows_{};
    interop::row_count window_rows_{};
    interop::virtual_row_index window_top_{};
    interop::row_count slot_shift_{};
    interop::row_count margin_rows_{};
    interop::row_count max_rows_{};
    interop::virtual_row_count total_rows_{};
    interop::scroll_render row_height_{1.0};
    interop::scroll_render view_top_{};
    std::int32_t offset_px_{};
    bool covered_{};
    bool needs_rebase_{};
};
} // namespace corehost::window

#pragma once

#include "libscrollbar/scrollbar.hpp"
#include "libinterop/render_geometry.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <limits>

namespace corehost::window
{
// A residual below the row-cache threshold must not be published as an
// unsnapped position: painting and selection invalidation both map screen rows
// through the published integer-row offset. Snap it once, before either sees it.
[[nodiscard]] inline interop::scroll_render snap_near_zero_scroll_pixels(interop::scroll_render pixels,
                                                                         interop::scroll_render row_height) noexcept
{
    assert(row_height > 0.0 && pixels >= 0.0);
    const auto whole = static_cast<std::size_t>(pixels / row_height);
    const auto residual = pixels - static_cast<interop::scroll_render>(whole) * row_height;
    if (residual <= 0.01)
    {
        return static_cast<interop::scroll_render>(whole) * row_height;
    }
    return pixels;
}

// UI-owned DIP viewport scroll offset and pending wheel/drag/row requests.
// Scrollbar animation and drawing live in renderer_scrollbar_state/renderer.
// This class owns no lock; callers must hold the owning window_render_model lock.
class window_scroll_state
{
  public:
    struct requests
    {
        int wheel{};
        interop::scroll_render drag{};
        bool drag_end{};
        interop::scroll_rows rows{};
        interop::virtual_row_index row{std::numeric_limits<interop::virtual_row_index>::max()};
    };

    void set_client_size(interop::dip_extent size) noexcept
    {
        client_size_ = size;
    }

    [[nodiscard]] interop::dip client_width() const noexcept
    {
        return client_size_.width;
    }

    [[nodiscard]] interop::dip client_height() const noexcept
    {
        return client_size_.height;
    }

    void request_wheel(int delta)
    {
        pending_.wheel += delta;
    }

    void request_drag(interop::scroll_render pixels)
    {
        pending_.drag += pixels;
    }

    void request_drag_end()
    {
        pending_.drag_end = true;
    }

    void request_rows(interop::scroll_rows rows)
    {
        pending_.rows += rows;
    }

    void request_row(interop::virtual_row_index history_row)
    {
        pending_.row = history_row;
    }

    [[nodiscard]] requests take_requests()
    {
        auto result = pending_;
        pending_ = {};
        return result;
    }

    [[nodiscard]] interop::virtual_row_index current_row() const noexcept
    {
        return current_row_;
    }

    void set_arrow_pressed(int arrow)
    {
        arrow_pressed_ = arrow;
    }

    [[nodiscard]] int arrow_pressed() const noexcept
    {
        return arrow_pressed_;
    }

    [[nodiscard]] interop::history_row_count history_size() const noexcept
    {
        return history_size_;
    }

    [[nodiscard]] interop::scroll_render pixels() const noexcept
    {
        return pixels_;
    }

    [[nodiscard]] interop::scroll_render view_top(interop::scroll_render row_height) const noexcept
    {
        return static_cast<interop::scroll_render>(history_size_) - pixels_ / row_height;
    }

    // Advances one renderer frame. The current pixels are passed as input; the
    // new pixels are owned by this state and are read by the worker, which then
    // applies them to the view. No view or row cache is mutated here.
    void update_on_frame(std::size_t history, bool alternate_active, std::size_t row_count,
                         interop::scroll_render row_height, bool resized, interop::scroll_render current_pixels)
    {
        assert(row_height > 0.0);
        if (resized)
        {
            reset_drag_tracking();
        }
        const auto requests = take_requests();
        auto pixels = current_pixels;
        const auto max_scroll = static_cast<interop::scroll_render>(history) * row_height;
        apply_pending_requests(pixels, requests, history, max_scroll, row_height);
        apply_pending_scroll(pixels, requests, history, row_count, row_height);
        if (alternate_active)
        {
            pixels = 0.0;
            reset_drag_tracking();
        }
        preserve_history_position(pixels, history, row_height);
        update_bounds(pixels, row_height, history);
        pixels = snap_near_zero_scroll_pixels(pixels, row_height);
        pixels_ = pixels;
        current_row_ = interop::to_virtual_row_index(static_cast<std::size_t>(pixels / row_height));
        first_update_ = false;
        history_size_ = interop::to_history_row_count(history);
    }

    [[nodiscard]] scrollbar::state scrollbar_state(std::size_t visible_rows,
                                                   interop::scroll_render row_height) const noexcept
    {
        assert(visible_rows <= std::numeric_limits<interop::row_count>::max());
        const auto total = history_size_ + visible_rows;
        assert(total <= std::numeric_limits<interop::virtual_row_count>::max());
        return {static_cast<interop::virtual_row_count>(total), static_cast<interop::row_count>(visible_rows),
                std::max(0.0, view_top(row_height))};
    }

  private:
    void apply_pending_requests(interop::scroll_render &pixels, const requests &pending, std::size_t history,
                                interop::scroll_render max_scroll, interop::scroll_render row_height) noexcept
    {
        const auto target_row = pending.row;
        if (target_row != std::numeric_limits<interop::virtual_row_index>::max())
        {
            const auto clamped = std::min<std::size_t>(target_row, history);
            pixels = static_cast<interop::scroll_render>(clamped) * row_height;
            at_top_ = history != 0 && clamped >= history;
            at_bottom_ = clamped == 0;
            reset_drag_tracking();
        }

        const auto pending_rows = pending.rows;
        if (pending_rows == 0.0)
        {
            return;
        }
        reset_drag_tracking();
        if (!((pending_rows > 0.0 && at_top_) || (pending_rows < 0.0 && at_bottom_)))
        {
            pixels = std::clamp(pixels + pending_rows * row_height, 0.0, max_scroll);
        }
        if (pending_rows < 0.0)
        {
            at_top_ = false;
        }
        else if (pending_rows > 0.0)
        {
            at_bottom_ = false;
        }
    }

    void apply_content_delta(interop::scroll_render &pixels, interop::scroll_render delta,
                             interop::scroll_render max_scroll) noexcept
    {
        if (delta == 0.0 || (delta > 0.0 && at_top_) || (delta < 0.0 && at_bottom_))
        {
            return;
        }
        pixels = std::clamp(pixels + delta, 0.0, max_scroll);
        if (delta < 0.0)
        {
            at_top_ = false;
        }
        else
        {
            at_bottom_ = false;
        }
    }

    void apply_pending_scroll(interop::scroll_render &pixels, const requests &pending, std::size_t history,
                              std::size_t row_count, interop::scroll_render row_height) noexcept
    {
        const auto max_scroll = static_cast<interop::scroll_render>(history) * row_height;
        const auto wheel_delta = pending.wheel;
        if (wheel_delta != 0)
        {
            reset_drag_tracking();
            apply_content_delta(pixels, static_cast<interop::scroll_render>(wheel_delta) / 120.0 * 3.0 * row_height,
                                max_scroll);
        }
        const auto drag_delta = pending.drag;
        const auto drag_end = pending.drag_end;
        if (history == 0)
        {
            reset_drag_tracking();
            return;
        }
        if (drag_delta == 0 && !drag_end)
        {
            return;
        }
        if (drag_delta != 0)
        {
            const auto client_height = client_size_.height > 0
                                           ? static_cast<interop::scroll_render>(client_size_.height)
                                           : static_cast<interop::scroll_render>(row_count) * row_height;
            const auto track_height = std::max(1.0, client_height - 48.0);
            const auto thumb_height = std::clamp(track_height * static_cast<interop::scroll_render>(row_count) /
                                                     static_cast<interop::scroll_render>(history + row_count),
                                                 std::min(24.0, track_height), track_height);
            const auto travel = std::max(1.0, track_height - thumb_height);
            const auto raw_delta = static_cast<interop::scroll_render>(drag_delta) * max_scroll / travel;
            drag_residual_ += raw_delta;
            if ((at_top_ && drag_residual_ > 0.0) || (at_bottom_ && drag_residual_ < 0.0))
            {
                drag_residual_ = 0.0;
                return;
            }
        }
        const auto row_delta = std::trunc(drag_residual_ / row_height);
        const auto pixel_delta = row_delta * row_height;
        if (pixel_delta == 0.0)
        {
            if (drag_end)
            {
                reset_drag_tracking();
            }
            return;
        }
        apply_content_delta(pixels, pixel_delta, max_scroll);
        drag_residual_ -= pixel_delta;
        if (drag_end || (at_top_ && drag_residual_ > 0.0) || (at_bottom_ && drag_residual_ < 0.0))
        {
            drag_residual_ = 0.0;
        }
        if (drag_end)
        {
            reset_drag_tracking();
        }
    }

    void reset_drag_tracking() noexcept
    {
        drag_residual_ = 0.0;
    }

    void preserve_history_position(interop::scroll_render &pixels, std::size_t history,
                                   interop::scroll_render row_height) noexcept
    {
        if (pixels > 0.0 && history > history_size_)
        {
            // Keep the viewed history row fixed when new output is appended.
            pixels += static_cast<interop::scroll_render>(history - history_size_) * row_height;
        }
    }

    void update_bounds(interop::scroll_render pixels, interop::scroll_render row_height, std::size_t history) noexcept
    {
        const auto max_scroll = static_cast<interop::scroll_render>(history) * row_height;
        if (history == 0)
        {
            at_top_ = false;
            at_bottom_ = true;
            return;
        }
        if (!at_top_)
        {
            at_top_ = pixels >= max_scroll - 0.5;
        }
        if (!at_bottom_)
        {
            at_bottom_ = pixels <= 0.5;
        }
    }

    interop::dip_extent client_size_{};
    interop::scroll_render pixels_{};
    interop::scroll_render drag_residual_{};
    interop::history_row_count history_size_{};
    // UI-owned request/arrow state; caller holds the owning UI model lock.
    requests pending_;
    interop::virtual_row_index current_row_{};
    int arrow_pressed_{-1};
    bool at_top_{};
    bool at_bottom_{true};
    bool first_update_{true};
};
} // namespace corehost::window

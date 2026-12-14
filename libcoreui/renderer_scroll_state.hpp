#pragma once

#include "renderer_row_cache.hpp"
#include "renderer_scrollbar_state.hpp"
#include "renderer_view.hpp"
#include "libscrollbar/scrollbar.hpp"
#include "win32/srwlock.hpp"

#include <algorithm>
#include <atomic>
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

// Owns viewport scroll offset and pending wheel/drag/row requests. Scrollbar
// animation and drawing live in renderer_scrollbar_state/renderer.
class renderer_scroll_state
{
  public:
    struct requests
    {
        int wheel{};
        int drag{};
        interop::scroll_rows rows{};
        interop::virtual_row_index row{std::numeric_limits<interop::virtual_row_index>::max()};
    };

    void set_client_size(interop::window_extent size) noexcept
    {
        client_size_ = size;
    }

    [[nodiscard]] interop::window_dimension client_width() const noexcept
    {
        return client_size_.width;
    }

    [[nodiscard]] interop::window_dimension client_height() const noexcept
    {
        return client_size_.height;
    }

    void request_wheel(int delta)
    {
        std::unique_lock lock{request_lock_};
        pending_.wheel += delta;
    }

    void request_drag(int pixels)
    {
        std::unique_lock lock{request_lock_};
        pending_.drag += pixels;
    }

    void request_rows(interop::scroll_rows rows)
    {
        std::unique_lock lock{request_lock_};
        pending_.rows += rows;
    }

    void request_row(interop::virtual_row_index history_row)
    {
        std::unique_lock lock{request_lock_};
        pending_.row = history_row;
    }

    [[nodiscard]] requests take_requests()
    {
        std::unique_lock lock{request_lock_};
        auto result = pending_;
        pending_ = {};
        return result;
    }

    [[nodiscard]] interop::virtual_row_index current_row()
    {
        std::unique_lock lock{request_lock_};
        return current_row_;
    }

    [[nodiscard]] renderer_scrollbar_state &scrollbar() noexcept
    {
        return scrollbar_;
    }

    [[nodiscard]] const renderer_scrollbar_state &scrollbar() const noexcept
    {
        return scrollbar_;
    }

    void set_arrow_pressed(int arrow)
    {
        std::unique_lock lock{request_lock_};
        arrow_pressed_ = arrow;
    }

    [[nodiscard]] int arrow_pressed()
    {
        std::unique_lock lock{request_lock_};
        return arrow_pressed_;
    }

    [[nodiscard]] interop::render fraction() const noexcept
    {
        return fraction_;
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

    // Advances one renderer frame. Returns true when the viewport content
    // changed and the row cache was rebuilt from scrolled rows.
    bool update(renderer_view &view, renderer_row_cache &rows, std::size_t row_count, interop::render cell_width,
                interop::scroll_render row_height, bool resized)
    {
        prepare_view(view, cell_width, row_height);
        const auto requests = take_requests();
        apply_pending_requests(view, requests, row_height);
        apply_pending_scroll(view, requests, row_count, row_height);
        if (view.alternate_active())
        {
            view.set_scroll_pixels(0.0);
        }
        preserve_history_position(view, row_height);
        const auto history = view.history_size();
        update_bounds(view, row_height, history);
        view.set_scroll_pixels(snap_near_zero_scroll_pixels(view.scroll_pixels(), row_height));
        const auto pixels = view.scroll_pixels();
        const auto changed = resized || first_update_ || std::abs(pixels - pixels_) > 0.01 || history != history_size_;
        if (!changed)
        {
            return false;
        }
        rebuild_scroll_rows(view, rows, row_height, history);
        return true;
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
    void prepare_view(renderer_view &view, interop::render cell_width, interop::scroll_render row_height) noexcept
    {
        view.set_scroll_row_height(row_height);
        view.set_cell_metrics(cell_width, static_cast<interop::render>(row_height));
    }

    void apply_pending_requests(renderer_view &view, const requests &pending,
                                interop::scroll_render row_height) noexcept
    {
        const auto target_row = pending.row;
        if (target_row != std::numeric_limits<interop::virtual_row_index>::max())
        {
            const auto history_rows = view.history_size();
            const auto clamped = std::min<std::size_t>(target_row, history_rows);
            view.set_scroll_pixels(static_cast<interop::scroll_render>(clamped) * row_height);
            at_top_ = history_rows != 0 && clamped >= history_rows;
            at_bottom_ = clamped == 0;
        }

        const auto pending_rows = pending.rows;
        if (pending_rows == 0.0)
        {
            return;
        }
        if (!((pending_rows > 0.0 && at_top_) || (pending_rows < 0.0 && at_bottom_)))
        {
            view.scroll_by_pixels(pending_rows * row_height);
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

    void apply_content_delta(renderer_view &view, interop::scroll_render delta) noexcept
    {
        if (delta == 0.0 || (delta > 0.0 && at_top_) || (delta < 0.0 && at_bottom_))
        {
            return;
        }
        view.scroll_by_pixels(delta);
        if (delta < 0.0)
        {
            at_top_ = false;
        }
        else
        {
            at_bottom_ = false;
        }
    }

    void apply_pending_scroll(renderer_view &view, const requests &pending, std::size_t row_count,
                              interop::scroll_render row_height) noexcept
    {
        const auto history_now = view.history_size();
        const auto wheel_delta = pending.wheel;
        if (wheel_delta != 0)
        {
            apply_content_delta(view, static_cast<interop::scroll_render>(wheel_delta) / 120.0 * 3.0 * row_height);
        }
        const auto drag_delta = pending.drag;
        if (drag_delta == 0 || history_now == 0)
        {
            return;
        }
        const auto client_height = client_size_.height > 0
                                       ? static_cast<interop::scroll_render>(client_size_.height)
                                       : static_cast<interop::scroll_render>(row_count) * row_height;
        const auto track_height = std::max(1.0, client_height - 48.0);
        const auto thumb_height = std::clamp(track_height * static_cast<interop::scroll_render>(row_count) /
                                                 static_cast<interop::scroll_render>(history_now + row_count),
                                             std::min(24.0, track_height), track_height);
        const auto travel = std::max(1.0, track_height - thumb_height);
        const auto max_scroll = static_cast<interop::scroll_render>(history_now) * row_height;
        apply_content_delta(view, static_cast<interop::scroll_render>(drag_delta) * max_scroll / travel);
    }

    void preserve_history_position(renderer_view &view, interop::scroll_render row_height) noexcept
    {
        const auto history = view.history_size();
        auto pixels = view.scroll_pixels();
        if (pixels > 0.0 && history > history_size_)
        {
            // Keep the viewed history row fixed when new output is appended.
            view.scroll_by_pixels(static_cast<interop::scroll_render>(history - history_size_) * row_height);
        }
    }

    void update_bounds(renderer_view &view, interop::scroll_render row_height, std::size_t history) noexcept
    {
        const auto pixels = view.scroll_pixels();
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

    void rebuild_scroll_rows(renderer_view &view, renderer_row_cache &rows, interop::scroll_render row_height,
                             std::size_t history)
    {
        const auto pixels = view.scroll_pixels();
        const auto whole = static_cast<std::size_t>(pixels / row_height);
        const auto fraction_pixels = pixels - static_cast<interop::scroll_render>(whole) * row_height;
        const bool extra = fraction_pixels > 0.01;
        rows.prepare_scrolled_rows(view, whole + (extra ? 1U : 0U), extra ? 1U : 0U);
        pixels_ = pixels;
        {
            std::unique_lock lock{request_lock_};
            current_row_ = interop::to_virtual_row_index(whole);
        }
        fraction_ = extra ? static_cast<interop::render>(1.0 - fraction_pixels / row_height) : 0.0f;
        first_update_ = false;
        history_size_ = interop::to_history_row_count(history);
    }

    interop::window_extent client_size_{};
    interop::scroll_render pixels_{};
    interop::render fraction_{};
    interop::history_row_count history_size_{};
    // UI-thread requests, arrow state, and current_row_ are published here for
    // the renderer thread. scrollbar_ itself is renderer-thread-only.
    win32::srwlock request_lock_;
    requests pending_;
    interop::virtual_row_index current_row_{};
    int arrow_pressed_{-1};
    renderer_scrollbar_state scrollbar_;
    bool at_top_{};
    bool at_bottom_{true};
    bool first_update_{true};
};
} // namespace corehost::window

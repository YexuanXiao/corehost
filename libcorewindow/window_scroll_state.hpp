#pragma once

#include "libscrollbar/scrollbar.hpp"
#include "libinterop/render_geometry.hpp"
#include "libinterop/window_geometry_calculations.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace corehost::window
{
// UI-owned DIP viewport scroll state and pending wheel/drag/row requests.
// The authoritative F lives in screen_buffer; this state stores only the
// sub-row pixel residual relative to the F passed in by the window owner. The
// displayed pixel position is derived from that F and residual.
// Scroll input is applied with F/residual-relative row arithmetic, never by
// storing an absolute pixel position and re-deriving a candidate F.
// This class owns no lock; callers must hold the owning window_render_model lock.
class window_scroll_state
{
  public:
    struct requests
    {
        int wheel{};
        interop::scroll_render drag{};
        interop::scroll_rows rows{};
        interop::virtual_row_index row{std::numeric_limits<interop::virtual_row_index>::max()};
        bool user_scroll{};
    };

    void set_client_size(interop::dip_extent size) noexcept
    {
        client_size_ = size;
    }

    void request_wheel(int delta)
    {
        pending_.wheel += delta;
        if (delta != 0)
        {
            pending_.user_scroll = true;
        }
    }

    void request_drag(interop::scroll_render pixels)
    {
        pending_.drag += pixels;
        if (pixels != 0.0)
        {
            pending_.user_scroll = true;
        }
    }

    void request_rows(interop::scroll_rows rows)
    {
        pending_.rows += rows;
        if (rows != 0.0)
        {
            pending_.user_scroll = true;
        }
    }

    void request_row(interop::virtual_row_index history_row)
    {
        pending_.row = history_row;
        pending_.user_scroll = true;
    }

    // Content/alternate changes reset the scroll position without counting as
    // a user scroll for K_active.
    void request_content_reset()
    {
        pending_.row = 0;
    }

    void end_drag() noexcept
    {
        // Drag motion is applied in pixel units on every update. Ending a drag
        // does not change the scroll position or the F-relative residual; it
        // only requires that no unapplied request remains.
        assert(pending_.wheel == 0 && pending_.drag == 0.0 && pending_.rows == 0.0 &&
               pending_.row == std::numeric_limits<interop::virtual_row_index>::max());
    }

    void set_arrow_pressed(int arrow)
    {
        arrow_pressed_ = arrow;
    }

    [[nodiscard]] int arrow_pressed() const noexcept
    {
        return arrow_pressed_;
    }

    [[nodiscard]] bool k_active() const noexcept
    {
        return k_active_;
    }

    [[nodiscard]] interop::scroll_render residual() const noexcept
    {
        return pixel_offset_;
    }

    // Display-facing pixel position above the top of M. The integer F anchor
    // remains the history/resize authority; the sub-row residual is part of the
    // displayed position, so continuous drag/wheel motion is visible.
    [[nodiscard]] interop::scroll_render pixels(interop::history_row_count lock_top, std::size_t history,
                                                interop::scroll_render row_height) const noexcept
    {
        return interop::scroll_pixels(lock_top, interop::to_history_row_count(history), pixel_offset_, row_height);
    }

    // Advances one UI frame and returns the F computed for the new position.
    // Only position-changing requests (user input or content/alternate reset)
    // may produce a new F; content sync and external F changes keep the passed
    // screen F. Callers that can change position publish the returned F.
    [[nodiscard]] interop::history_row_count update_on_frame(interop::history_row_count lock_top, std::size_t history,
                                                             bool alternate_active, std::size_t row_count,
                                                             interop::scroll_render row_height, bool resized) noexcept
    {
        assert(row_height > 0.0);
        assert(lock_top <= history);
        const auto requests = take_requests();
        const bool user_scroll = requests.user_scroll;
        const bool request_changes_position = requests.wheel != 0 || requests.drag != 0.0 || requests.rows != 0.0 ||
                                              requests.row != std::numeric_limits<interop::virtual_row_index>::max();
        auto new_lock = lock_top;
        auto new_offset = clamp_residual(pixel_offset_, row_height);
        if (alternate_active || history == 0)
        {
            new_lock = 0;
            new_offset = 0.0;
        }
        else if (request_changes_position)
        {
            apply_requested_position(new_lock, new_offset, requests, history, row_count, row_height);
        }
        update_bottom(new_lock, new_offset, history);
        if (new_lock == 0 || resized)
        {
            k_active_ = false;
        }
        else if (user_scroll && !at_bottom_)
        {
            k_active_ = true;
        }
        assert(!k_active_ || new_lock != 0);
        pixel_offset_ = new_offset;
        return new_lock;
    }

  private:
    [[nodiscard]] static interop::scroll_render clamp_residual(interop::scroll_render residual,
                                                               interop::scroll_render row_height) noexcept
    {
        assert(row_height > 0.0);
        if (residual < 0.0)
        {
            return 0.0;
        }
        if (residual < row_height)
        {
            return residual;
        }
        return std::nextafter(row_height, 0.0);
    }

    [[nodiscard]] static interop::history_row_count row_from_rows(std::size_t rows) noexcept
    {
        return interop::to_history_row_count(rows);
    }

    void update_bottom(interop::history_row_count lock_top, interop::scroll_render residual,
                       std::size_t history) noexcept
    {
        if (history == 0)
        {
            at_bottom_ = true;
            return;
        }
        at_bottom_ = lock_top == 0 && residual <= 0.5;
    }

    void apply_requested_position(interop::history_row_count &lock_top, interop::scroll_render &residual,
                                  const requests &pending, std::size_t history, std::size_t row_count,
                                  interop::scroll_render row_height) noexcept
    {
        if (pending.row != std::numeric_limits<interop::virtual_row_index>::max())
        {
            const auto target = std::min<std::size_t>(pending.row, history);
            if (target == 0)
            {
                lock_top = 0;
                residual = 0.0;
            }
            else
            {
                lock_top = row_from_rows(history - target + 1);
                residual = 0.0;
            }
        }
        if (pending.rows != 0.0)
        {
            apply_row_delta(lock_top, residual, pending.rows, history, row_height);
        }
        if (pending.wheel != 0)
        {
            apply_row_delta(lock_top, residual, static_cast<interop::scroll_render>(pending.wheel) / 120.0 * 3.0,
                            history, row_height);
        }
        if (pending.drag == 0.0)
        {
            return;
        }
        const auto client_height = client_size_.height > 0 ? static_cast<interop::render>(client_size_.height)
                                                           : static_cast<interop::render>(row_count) *
                                                                 static_cast<interop::render>(row_height);
        const scrollbar::state bar_state{
            interop::scroll_total_rows(interop::to_history_row_count(history), interop::to_row_count(row_count)),
            interop::to_row_count(row_count), 0.0f};
        const auto geometry =
            scrollbar::compute(0.0f, 0.0f, scrollbar::default_width, client_height, bar_state, scrollbar::track_inset);
        const auto travel = std::max(1.0, static_cast<interop::scroll_render>(geometry.track_height) -
                                              static_cast<interop::scroll_render>(geometry.thumb_height));
        const auto row_delta =
            static_cast<interop::scroll_render>(pending.drag) * static_cast<interop::scroll_render>(history) / travel;
        apply_row_delta(lock_top, residual, row_delta, history, row_height);
    }

    static void apply_row_delta(interop::history_row_count &lock_top, interop::scroll_render &residual,
                                interop::scroll_render row_delta, std::size_t history,
                                interop::scroll_render row_height) noexcept
    {
        assert(history != 0);
        assert(row_height > 0.0);
        if (row_delta == 0.0)
        {
            return;
        }
        if (lock_top == 0)
        {
            apply_zero_anchor_delta(lock_top, residual, row_delta, history, row_height);
        }
        else
        {
            apply_main_anchor_delta(lock_top, residual, row_delta, history, row_height);
        }
    }

    // F>0 top row is F-1. Apply the row delta relative to that row: whole row
    // shifts never get mixed into the sub-row residual, so a large F and a
    // residual close to row_height cannot cancel each other.
    static void apply_main_anchor_delta(interop::history_row_count &lock_top, interop::scroll_render &residual,
                                        interop::scroll_render row_delta, std::size_t history,
                                        interop::scroll_render row_height) noexcept
    {
        const auto start_residual = lock_top == history ? 0.0 : clamp_residual(residual, row_height);
        const auto top = static_cast<interop::scroll_render>(lock_top - 1) + start_residual / row_height;
        if (row_delta >= top)
        {
            lock_top = 1;
            residual = 0.0;
            return;
        }
        if (row_delta <= top - static_cast<interop::scroll_render>(history))
        {
            lock_top = 0;
            residual = 0.0;
            return;
        }
        const auto whole = std::floor(row_delta);
        const auto fraction = row_delta - whole;
        const auto residual_shifted = start_residual - fraction * row_height;
        const auto carry = std::floor(residual_shifted / row_height);
        const auto remainder = residual_shifted - carry * row_height;
        assert((carry == -1.0 || carry == 0.0) && remainder >= 0.0 && remainder < row_height);
        const auto base_row = static_cast<std::int64_t>(lock_top - 1) - static_cast<std::int64_t>(whole) +
                              static_cast<std::int64_t>(carry);
        if (base_row < 0)
        {
            lock_top = 1;
            residual = 0.0;
        }
        else if (base_row >= static_cast<std::int64_t>(history))
        {
            lock_top = 0;
            residual = 0.0;
        }
        else if (base_row == static_cast<std::int64_t>(history) - 1)
        {
            if (remainder == 0.0)
            {
                lock_top = row_from_rows(history);
                residual = 0.0;
            }
            else
            {
                lock_top = 0;
                residual = clamp_residual(row_height - remainder, row_height);
            }
        }
        else
        {
            lock_top = row_from_rows(static_cast<std::size_t>(base_row + 1));
            residual = clamp_residual(remainder, row_height);
        }
    }

    // F==0 top is M. The row delta is split so an integer number of rows keeps
    // the existing residual intact; only the fractional part participates in
    // the F=0 boundary calculation.
    static void apply_zero_anchor_delta(interop::history_row_count &lock_top, interop::scroll_render &residual,
                                        interop::scroll_render row_delta, std::size_t history,
                                        interop::scroll_render row_height) noexcept
    {
        const auto start_residual = clamp_residual(residual, row_height);
        const auto top = static_cast<interop::scroll_render>(history) - start_residual / row_height;
        if (row_delta >= top)
        {
            lock_top = 1;
            residual = 0.0;
            return;
        }
        if (row_delta <= top - static_cast<interop::scroll_render>(history))
        {
            lock_top = 0;
            residual = 0.0;
            return;
        }
        const auto whole = std::floor(row_delta);
        const auto fraction = row_delta - whole;
        const auto shifted = start_residual + fraction * row_height;
        const auto carry = std::floor(shifted / row_height);
        const auto remainder = shifted - carry * row_height;
        assert((carry == 0.0 || carry == 1.0) && remainder >= 0.0 && remainder < row_height);
        const auto total_shift = static_cast<std::int64_t>(whole) + static_cast<std::int64_t>(carry);
        if (total_shift < 0)
        {
            lock_top = 0;
            residual = 0.0;
        }
        else if (total_shift == 0)
        {
            lock_top = 0;
            residual = clamp_residual(remainder, row_height);
        }
        else if (total_shift >= static_cast<std::int64_t>(history))
        {
            lock_top = 1;
            residual = 0.0;
        }
        else if (remainder == 0.0)
        {
            lock_top = row_from_rows(history - static_cast<std::size_t>(total_shift) + 1);
            residual = 0.0;
        }
        else
        {
            lock_top = row_from_rows(history - static_cast<std::size_t>(total_shift));
            residual = clamp_residual(row_height - remainder, row_height);
        }
    }

    [[nodiscard]] requests take_requests() noexcept
    {
        auto result = pending_;
        pending_ = {};
        return result;
    }

    interop::dip_extent client_size_{};
    interop::scroll_render pixel_offset_{};
    // UI-owned request/arrow state; caller holds the owning UI model lock.
    requests pending_;
    int arrow_pressed_{-1};
    bool at_bottom_{true};
    bool k_active_{};
};
} // namespace corehost::window

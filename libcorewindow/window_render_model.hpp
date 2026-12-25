#pragma once

#include "cell_grid_layout.hpp"
#include "libinterop/cell_geometry.hpp"
#include "libinterop/dpi.hpp"
#include "libinterop/window_geometry.hpp"
#include "libinterop/window_geometry_calculations.hpp"
#include "libscrollbar/scrollbar.hpp"
#include "libuitext/text_engine.hpp"
#include "window_scroll_state.hpp"
#include "window_scroll_snapshot.hpp"
#include "win32/srwlock.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <shared_mutex>

namespace corehost::window
{

// UI-owned scroll state in DIPs. Only renderer_scroll_snapshot() converts it to
// the physical pixels consumed by the renderer.
struct window_dip_scroll_snapshot
{
    // Distance above the top of M in DIPs, including the sub-row residual.
    interop::scroll_render pixels{};
    interop::history_row_count history{};
    int arrow_pressed{-1};
    interop::scroll_render row_height{};
};

// UI-owned DIP layout model. It receives configuration/viewport inputs, updates
// only its own state, and returns layout/metrics results to callers. The
// renderer must not read this instance directly; callers that need renderer
// data pass the returned values through the render model boundary.
class window_render_model
{
  public:
    window_render_model() = default;
    window_render_model(const window_render_model &) = delete;
    window_render_model &operator=(const window_render_model &) = delete;

    void initialize(const uitext::cell_metrics &initial_metrics)
    {
        std::unique_lock lock{lock_};
        assert(!initialized_);
        base_metrics_ = initial_metrics;
        initialized_ = true;
    }

    // Establishes the DPI before the window has a client area. This is only for
    // the startup window-creation interval; normal input uses update_viewport()
    // so DPI and client size change under one lock.
    void set_dpi(UINT dpi) noexcept
    {
        std::unique_lock lock{lock_};
        assert(initialized_);
        assert(dpi != 0);
        dpi_ = dpi;
    }

    // Called at the window input boundary. client is physical; the model keeps
    // DIP viewport/layout/scroll state. dpi is the validated value decided at
    // startup or WM_DPICHANGED.
    void update_viewport(interop::window_extent client, UINT dpi) noexcept
    {
        std::unique_lock lock{lock_};
        assert(initialized_);
        assert(dpi != 0);
        dpi_ = dpi;
        physical_client_size_ = client;
        client_size_ = interop::dip_extent{interop::pixels_to_dip(static_cast<float>(client.width), dpi),
                                           interop::pixels_to_dip(static_cast<float>(client.height), dpi)};
        scroll_.set_client_size(client_size_);
    }

    [[nodiscard]] UINT dpi() const noexcept
    {
        std::shared_lock lock{lock_};
        assert(dpi_ != 0);
        return dpi_;
    }

    [[nodiscard]] interop::window_extent physical_client_size() const noexcept
    {
        std::shared_lock lock{lock_};
        assert(initialized_);
        return physical_client_size_;
    }

    [[nodiscard]] interop::dip_extent client_size() const noexcept
    {
        std::shared_lock lock{lock_};
        assert(initialized_);
        return client_size_;
    }

    [[nodiscard]] uitext::cell_metrics cell_metrics() const noexcept
    {
        std::shared_lock lock{lock_};
        assert(initialized_);
        return base_metrics_;
    }

    [[nodiscard]] interop::cell_extent grid_size() const noexcept
    {
        std::shared_lock lock{lock_};
        assert(initialized_);
        const auto layout = layout_for(client_size_);
        return interop::cell_extent{layout.columns(), layout.rows()};
    }

    [[nodiscard]] cell_grid_layout presented_layout() const noexcept
    {
        std::shared_lock lock{lock_};
        assert(initialized_);
        return layout_for(client_size_);
    }

    void update_scroll_content(interop::history_row_count lock_top, std::size_t history, bool alternate_active,
                               std::size_t rows, bool resized) noexcept
    {
        std::unique_lock lock{lock_};
        assert(initialized_);
        if (scroll_content_initialized_ && alternate_active != scroll_alternate_active_)
        {
            scroll_.request_content_reset();
        }
        scroll_history_ = history;
        scroll_alternate_active_ = alternate_active;
        scroll_rows_ = rows;
        scroll_content_initialized_ = true;
        const auto new_lock = update_scroll_locked(lock_top, resized);
        // Content updates are not user scrolling. Outside alternate screen the
        // UI must preserve the screen-authoritative F; only alternate reset is
        // allowed to collapse it to the alt page's implicit zero anchor.
        assert(alternate_active || new_lock == lock_top);
    }

    [[nodiscard]] interop::history_row_count scroll_by_wheel(interop::history_row_count lock_top, int delta) noexcept
    {
        std::unique_lock lock{lock_};
        assert(initialized_ && scroll_content_initialized_);
        scroll_.request_wheel(delta);
        return update_scroll_locked(lock_top, false);
    }

    [[nodiscard]] interop::history_row_count scroll_by_drag_pixels(interop::history_row_count lock_top,
                                                                   interop::scroll_render pixels) noexcept
    {
        std::unique_lock lock{lock_};
        assert(initialized_ && scroll_content_initialized_);
        scroll_.request_drag(pixels);
        return update_scroll_locked(lock_top, false);
    }

    void end_scroll_drag() noexcept
    {
        std::unique_lock lock{lock_};
        assert(initialized_ && scroll_content_initialized_);
        scroll_.end_drag();
    }

    [[nodiscard]] interop::history_row_count scroll_by_rows(interop::history_row_count lock_top,
                                                            interop::scroll_rows rows) noexcept
    {
        std::unique_lock lock{lock_};
        assert(initialized_ && scroll_content_initialized_);
        scroll_.request_rows(rows);
        return update_scroll_locked(lock_top, false);
    }

    [[nodiscard]] interop::history_row_count set_scroll_row(interop::history_row_count lock_top,
                                                            interop::virtual_row_index history_row) noexcept
    {
        std::unique_lock lock{lock_};
        assert(initialized_ && scroll_content_initialized_);
        scroll_.request_row(history_row);
        return update_scroll_locked(lock_top, false);
    }

    void set_scrollbar_arrow_pressed(int arrow) noexcept
    {
        std::unique_lock lock{lock_};
        assert(initialized_);
        scroll_.set_arrow_pressed(arrow);
    }

    [[nodiscard]] window_dip_scroll_snapshot scroll_snapshot(interop::history_row_count lock_top,
                                                             std::size_t history) const noexcept
    {
        std::shared_lock lock{lock_};
        assert(initialized_ && scroll_content_initialized_);
        const auto row_height = line_height_locked();
        return window_dip_scroll_snapshot{scroll_.pixels(lock_top, history, row_height),
                                          interop::to_history_row_count(history), scroll_.arrow_pressed(), row_height};
    }

    [[nodiscard]] scrollbar::geometry scrollbar_geometry(interop::history_row_count lock_top,
                                                         std::size_t history) const noexcept
    {
        std::shared_lock lock{lock_};
        assert(initialized_ && scroll_content_initialized_);
        const auto client = client_size_;
        const auto rows = std::max<std::size_t>(layout_for(client).rows(), 1);
        const auto row_height = line_height_locked();
        const auto history_count = interop::to_history_row_count(history);
        const auto pixels = scroll_.pixels(lock_top, history_count, row_height);
        const auto top = interop::scroll_view_top(history_count, pixels, row_height);
        const auto state = scrollbar::state{interop::scroll_total_rows(history_count, interop::to_row_count(rows)),
                                            interop::to_row_count(rows), top};
        return scrollbar::compute(client.width - scrollbar::default_width, 0.0f, scrollbar::default_width,
                                  client.height, state, scrollbar::track_inset);
    }

    [[nodiscard]] interop::scroll_rows scrollbar_track_rows(interop::history_row_count lock_top, std::size_t history,
                                                            const scrollbar::geometry &geometry,
                                                            interop::dip y) const noexcept
    {
        std::shared_lock lock{lock_};
        assert(initialized_ && scroll_content_initialized_);
        const auto travel = std::max(1.0f, geometry.track_height - geometry.thumb_height);
        const auto fraction = std::clamp((y - geometry.track_y - geometry.thumb_height * 0.5f) / travel, 0.0f, 1.0f);
        const auto row_height = line_height_locked();
        const auto history_count = interop::to_history_row_count(history);
        const auto pixels = scroll_.pixels(lock_top, history_count, row_height);
        const auto current_top = interop::scroll_view_top(history_count, pixels, row_height);
        const auto jump_top = static_cast<double>(fraction) * static_cast<double>(history);
        return current_top - jump_top;
    }

    // Provider boundary: the renderer consumes physical pixels while the UI
    // state is in DIPs. This conversion happens once under the model lock.
    [[nodiscard]] window_scroll_snapshot renderer_scroll_snapshot(interop::history_row_count lock_top,
                                                                  std::size_t history) const noexcept
    {
        std::shared_lock lock{lock_};
        assert(initialized_ && scroll_content_initialized_);
        assert(dpi_ != 0);
        const auto scale = interop::dpi_scale(dpi_);
        const auto row_height = line_height_locked();
        return window_scroll_snapshot{scroll_.pixels(lock_top, history, row_height) * scale,
                                      interop::to_history_row_count(history),
                                      lock_top,
                                      scroll_.residual() * scale,
                                      scroll_.arrow_pressed(),
                                      row_height * scale,
                                      scroll_.k_active()};
    }

    void set_dark(bool dark) noexcept
    {
        std::unique_lock lock{lock_};
        dark_ = dark;
    }

    [[nodiscard]] bool dark() const noexcept
    {
        std::shared_lock lock{lock_};
        return dark_;
    }

    void set_transparent(bool transparent) noexcept
    {
        std::unique_lock lock{lock_};
        transparent_ = transparent;
    }

    [[nodiscard]] bool transparent() const noexcept
    {
        std::shared_lock lock{lock_};
        return transparent_;
    }

  private:
    [[nodiscard]] interop::scroll_render line_height_locked() const noexcept
    {
        return static_cast<interop::scroll_render>(
            interop::cell_line_height(base_metrics_.ascent, base_metrics_.descent, base_metrics_.line_gap));
    }

    [[nodiscard]] interop::history_row_count update_scroll_locked(interop::history_row_count lock_top,
                                                                  bool resized) noexcept
    {
        const auto row_height = line_height_locked();
        assert(row_height > 0.0);
        return scroll_.update_on_frame(lock_top, scroll_history_, scroll_alternate_active_, scroll_rows_, row_height,
                                       resized);
    }

    [[nodiscard]] cell_grid_layout layout_for(interop::dip_extent client) const noexcept
    {
        const auto line_height =
            interop::cell_line_height(base_metrics_.ascent, base_metrics_.descent, base_metrics_.line_gap);
        const auto content_width = interop::content_width_for_client(client.width, scrollbar::default_width);
        return cell_grid_layout::make(base_metrics_.advance, line_height, content_width, client.height);
    }

    mutable win32::srwlock lock_;
    uitext::cell_metrics base_metrics_{};
    interop::dip_extent client_size_{};
    interop::window_extent physical_client_size_{};
    UINT dpi_{};
    window_scroll_state scroll_;
    std::size_t scroll_history_{};
    std::size_t scroll_rows_{};
    bool scroll_alternate_active_{};
    bool scroll_content_initialized_{};
    bool dark_{true};
    bool transparent_{};
    bool initialized_{};
};
} // namespace corehost::window

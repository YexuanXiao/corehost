#pragma once

#include "libuitext/cell_atlas.hpp"
#include "libinterop/cell_geometry.hpp"
#include "common/utility/abi_string.hpp"
#include "common/utility/log.hpp"
#include "common/utility/raw_buffer.hpp"
#include "libuitext/color_cell_atlas.hpp"
#include "libconfig/config.hpp"
#include "cell_grid_layout.hpp"
#include "renderer_committed_frame.hpp"
#include "renderer_view.hpp"
#include "renderer_row_applier.hpp"
#include "renderer_row_cache.hpp"
#include "renderer_row_quad_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "renderer_quad_utils.hpp"
#include "renderer_config.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_grid_painter.hpp"
#include "renderer_thread_host.hpp"
#include "renderer_scroll_state.hpp"
#include "renderer_scroll_repaint.hpp"
#include "renderer_scrollbar_renderer.hpp"
#include "renderer_overlay_quads.hpp"
#include "renderer_presenter.hpp"
#include "renderer_atlas_submit.hpp"
#include "renderer_device_recovery.hpp"
#include "renderer_wait_timeout.hpp"
#include "libconfig/console_config.hpp"
#include "console_theme.hpp"
#include "libscrollbar/scrollbar.hpp"
#include "libd3d12ui/d3d12_window_renderer.hpp"
#include "libuitext/text_engine.hpp"
#include "libinterop/virtual_geometry.hpp"
#include "libinterop/window_geometry.hpp"
#include "common/win32/composition_clock.hpp"
#include "common/win32/event.hpp"
#include "common/win32/handle.hpp"
#include "common/win32/srwlock.hpp"
#include <cstdint>
#include <chrono>
#include "common/win32/thread.hpp"

#include <Windows.h>

#include <algorithm>
#include <cassert>
#include <functional>
#include <limits>
#include <array>
#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace corehost::window
{
// Owns the renderer, text engine and atlas. It samples console damage on
// compositor clock ticks and presents only when something changed.
template <typename Provider>
class renderer_view_worker
{
  public:
    renderer_view_worker(const config::corehost_config &config, Provider &source, win32::event_view damage_event)
        : config_{config}, scheme_{corehost::renderer_config::select_scheme(config.color, true)}, provider_{source},
          damage_event_{damage_event}, text_{config},
          grid_painter_{config_, scheme_, view_, row_cache_, glyphs_, scroll_, presenter_}
    {
    }

    renderer_view_worker(const renderer_view_worker &) = delete;
    renderer_view_worker &operator=(const renderer_view_worker &) = delete;

    void set_transparent_background(bool transparent) noexcept
    {
        presenter_.set_transparent(transparent);
    }

    // 切换明/暗配色；由渲染线程在下一帧应用并整帧重画。
    void set_dark(bool dark) noexcept
    {
        pending_dark_.store(dark, std::memory_order_relaxed);
        pending_dark_set_.store(true, std::memory_order_release);
        request_redraw();
    }

    void set_scrollbar_arrow_pressed(int arrow) noexcept
    {
        scroll_.set_arrow_pressed(arrow);
        request_redraw();
    }

    void scroll_by_wheel(int delta) noexcept
    {
        scroll_.request_wheel(delta);
        thread_host_.wake();
    }

    void scroll_by_drag_pixels(int pixels) noexcept
    {
        scroll_.request_drag(pixels);
        thread_host_.wake();
    }

    void scroll_by_rows(interop::scroll_rows rows) noexcept
    {
        scroll_.request_rows(rows);
        thread_host_.wake();
    }

    void set_scroll_row(interop::virtual_row_index history_row) noexcept
    {
        scroll_.request_row(history_row);
        thread_host_.wake();
    }

    void request_redraw() noexcept
    {
        redraw_requested_.store(true, std::memory_order_relaxed);
        thread_host_.wake();
    }

    using grid_dimensions = interop::cell_extent;

    [[nodiscard]] grid_dimensions grid_size() const noexcept
    {
        return interop::unpack_cell_extent(grid_size_cache_.load(std::memory_order_acquire));
    }

    // Startup has no rendered frame yet; measure the configured font at the
    // target DPI so the initial window client area can match the requested
    // console grid instead of assuming an 8x16 DIP cell.
    [[nodiscard]] uitext::cell_metrics cell_metrics_for_dpi(UINT dpi) const noexcept
    {
        auto metrics = text_.metrics();
        const auto scale = dpi != 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
        metrics.ascent *= scale;
        metrics.descent *= scale;
        metrics.line_gap *= scale;
        metrics.advance *= scale;
        assert(metrics.advance > 0.0f);
        assert(metrics.ascent + metrics.descent + metrics.line_gap > 0.0f);
        return metrics;
    }

    // UI-thread resize path: derive the console grid from the last presented
    // cell metrics, scaled to the current DPI. The renderer only publishes the
    // initial grid; subsequent resizes must not come back through this thread.
    [[nodiscard]] grid_dimensions grid_for_client_size(interop::window_extent client, UINT dpi) noexcept
    {
        std::unique_lock lock{presented_scroll_lock_};
        const auto scale = static_cast<float>(dpi) / 96.0f;
        const auto advance = presented_advance_ * scale;
        const auto line_height = presented_line_height_ * scale;
        const auto scrollbar_width = scrollbar::default_width * scale;
        const auto content_width = std::max(1.0f, static_cast<float>(client.width) - scrollbar_width);
        const auto layout =
            cell_grid_layout::make(advance, line_height, content_width, static_cast<float>(client.height));
        return grid_dimensions{layout.columns(), layout.rows()};
    }

    [[nodiscard]] std::size_t grid_rows() const noexcept
    {
        return grid_size().rows;
    }

    [[nodiscard]] win32::handle_view grid_event() noexcept
    {
        return thread_host_.grid_view();
    }

    // 等首帧网格尺寸就绪。渲染线程初始化失败时会置位 stop_event 而不是 grid_event，
    // 所以这里必须同时等两者，否则调用方会永久挂住。
    // 返回 true 表示拿到了尺寸，false 表示渲染器在报告尺寸之前就停了。
    bool wait_for_initial_grid()
    {
        const auto wait = win32::wait_any(thread_host_.grid_event(), thread_host_.stop_event(), INFINITE);
        if (wait.signaled() && wait.index == 0)
        {
            LOG2("initial grid ready");
            return true;
        }
        LOG2("renderer stopped before reporting an initial grid");
        return false;
    }

    [[nodiscard]] std::size_t scroll_row()
    {
        return scroll_.current_row();
    }

    struct scroll_snapshot
    {
        interop::virtual_row_index row{};
        interop::history_row_count history{};
    };

    static_assert(sizeof(scroll_snapshot) == 8);

    [[nodiscard]] scroll_snapshot presented_scroll()
    {
        std::unique_lock lock{presented_scroll_lock_};
        return presented_scroll_;
    }

    [[nodiscard]] cell_grid_layout presented_layout(UINT dpi)
    {
        std::unique_lock lock{presented_scroll_lock_};
        const auto scale = static_cast<float>(dpi) / 96.0f;
        return cell_grid_layout::make(presented_advance_ * scale, presented_line_height_ * scale,
                                      presented_content_width_ * scale, presented_height_ * scale);
    }
    // 供 UIA 只读访问渲染器镜像：调用方必须持有 mirror_lock()（共享或独占）。
    [[nodiscard]] renderer_view &mirror() noexcept
    {
        return view_;
    }

    [[nodiscard]] win32::srwlock &mirror_lock() noexcept
    {
        return mirror_lock_;
    }

    void start(HWND window)
    {
        assert(window != nullptr);
        window_ = window;
        thread_host_.start(&renderer_view_worker::thread_entry, this);
    }

    void stop_and_join()
    {
        thread_host_.stop_and_join();
    }

  private:
    static DWORD WINAPI thread_entry(LPVOID self)
    {
        static_cast<renderer_view_worker *>(self)->run();
        return 0;
    }

    void mark_selection_rows(const corehost::console::selection_range &selection)
    {
        if (!selection.active)
        {
            return;
        }
        const auto top = std::min(selection.anchor_y, selection.caret_y);
        const auto bottom = std::max(selection.anchor_y, selection.caret_y);
        const auto cell_height = frame_metrics_.ascent + frame_metrics_.descent + frame_metrics_.line_gap;
        const auto view_top = scroll_.view_top(static_cast<interop::scroll_render>(cell_height));
        for (std::size_t y = 0; y < frame_rows_; ++y)
        {
            const auto virtual_row =
                static_cast<std::size_t>(std::max(0.0, std::floor(view_top + static_cast<interop::scroll_render>(y))));
            if (virtual_row < top || virtual_row > bottom || selection_dirty_marked_[y])
            {
                continue;
            }
            selection_dirty_marked_[y] = 1;
            selection_dirty_rows_.push_back(interop::to_row_count(y));
        }
    }

    void build_content_quads(bool force_full, bool glyph_reset)
    {
        const renderer_grid_painter::frame frame{
            .columns = interop::to_column_count(frame_columns_),
            .rows = interop::to_row_count(frame_rows_),
            .composition = committed_.composition(),
            .composition_x = interop::to_column_count(committed_.composition_x()),
            .composition_y = interop::to_row_count(committed_.composition_y()),
            .text_blink_on = committed_.text_blink_on(),
            .metrics = frame_metrics_,
        };
        const bool rebuild_all = force_full || row_quads_.size() != frame_rows_ || glyph_reset;
        if (rebuild_all)
        {
            row_quads_.reset(frame_rows_);
        }
        else
        {
            row_cache_.mark_rows_dirty(transient_rows_);
        }
        grid_painter_.begin_frame(frame, glyph_reset || frame_dpi_changed_);
        bool any_blinking = false;
        if (rebuild_all)
        {
            for (std::size_t y = 0; y < frame_rows_; ++y)
            {
                auto &row = row_quads_.prepare(y);
                any_blinking |= grid_painter_.paint_row(row, y);
            }
        }
        else
        {
            for (const auto y : row_cache_.dirty_rows())
            {
                if (y < frame_rows_)
                {
                    any_blinking |= grid_painter_.paint_row(row_quads_.prepare(y), y);
                }
            }
        }
        row_quads_.compose(content_quads_);
        const auto current_transient_rows = grid_painter_.transient_rows();
        transient_rows_.assign(current_transient_rows.begin(), current_transient_rows.end());
        LOG2("content quads full=%d rows=%zu rowquads=%zu dirty=%zu dirtyfull=%d changed=%d content=%zu transient=%zu "
             "view0=%04x",
             rebuild_all ? 1 : 0, frame_rows_, row_quads_.size(), row_cache_.dirty_rows().size(),
             row_cache_.dirty_full() ? 1 : 0, frame_changed_ ? 1 : 0, content_quads_.text_count(),
             transient_rows_.size(), view_.buffer().at(0, 0).primary());
        committed_.update_blinking_text(rebuild_all, any_blinking);
        row_cache_.clear_dirty_rows();
        last_scroll_row_ = scroll_.current_row();
        last_scroll_history_ = view_.history_size();
        last_scroll_fraction_ = scroll_.fraction();
        scroll_snapshot_valid_ = true;
    }

    bool prepare_incremental_scroll()
    {
        const auto fraction = scroll_.fraction();
        // A fractional row offset changes the screen-row to virtual-row
        // mapping, so the cached selection layer is still valid only for
        // whole-row scrolling. Whole-row selection auto-scroll can use the
        // incremental path; changed selection rows are rebuilt separately
        // from selection_dirty_rows_.
        if (!frame_scroll_changed_ || !scroll_snapshot_valid_ || frame_resized_ || frame_dpi_changed_ ||
            frame_changed_ || (view_.selection().active && (fraction != 0.0f || last_scroll_fraction_ != 0.0f)) ||
            !transient_rows_.empty() || row_quads_.size() != frame_rows_ || row_cache_.dirty_full() ||
            glyphs_.needs_reset() || glyphs_.scalar_cache_generation() != glyph_scalar_generation_ ||
            glyphs_.color_generation() != glyph_color_generation_)
        {
            return false;
        }
        const auto history = view_.history_size();
        if (history != last_scroll_history_)
        {
            return false;
        }
        const auto current_row = scroll_.current_row();
        const auto delta = static_cast<int>(current_row) - static_cast<int>(last_scroll_row_);
        // fraction 非零时多覆盖一行（extra），它参与屏幕行→虚拟行的映射，
        // 所以重排量与像素平移都必须计入它的增减。
        const auto shift = scroll_row_shift(delta, fraction, last_scroll_fraction_);
        if (shift <= -static_cast<int>(frame_rows_) || shift >= static_cast<int>(frame_rows_))
        {
            return false;
        }
        const auto pixel_shift = scroll_pixel_shift(delta, fraction, last_scroll_fraction_);
        row_quads_.shift_rows(shift);
        row_quads_.translate_y(pixel_shift * frame_row_height_);

        scroll_dirty_rows_.resize(frame_rows_);
        const auto dirty_count = scroll_repaint_rows(shift, pixel_shift, frame_rows_, scroll_dirty_rows_);
        scroll_dirty_rows_.resize(dirty_count);
        row_cache_.mark_rows_dirty(scroll_dirty_rows_);
        return true;
    }

    void build_selection_quads(std::span<const interop::row_count> rows)
    {
        const renderer_grid_painter::frame frame{
            .columns = interop::to_column_count(frame_columns_),
            .rows = interop::to_row_count(frame_rows_),
            .composition = committed_.composition(),
            .composition_x = interop::to_column_count(committed_.composition_x()),
            .composition_y = interop::to_row_count(committed_.composition_y()),
            .text_blink_on = committed_.text_blink_on(),
            .metrics = frame_metrics_,
        };
        grid_painter_.begin_selection_frame(frame);
        for (const auto y : rows)
        {
            if (y < frame_rows_)
            {
                grid_painter_.paint_selection_row(row_quads_.prepare(y), y);
            }
        }
        row_quads_.compose(content_quads_);
    }

    void build_cursor_quads()
    {
        cursor_quads_.begin_frame();
        if (!committed_.cursor_visible(scroll_.pixels()))
        {
            return;
        }
        overlay::append_cursor_quad(cursor_quads_, committed_.cursor_position(), committed_.cursor_appearance(),
                                    config_.cursor, row_cache_.cells(), row_cache_.styles(),
                                    interop::to_column_count(frame_columns_), interop::to_row_count(frame_rows_),
                                    frame_metrics_.advance,
                                    frame_metrics_.ascent + frame_metrics_.descent + frame_metrics_.line_gap, scheme_,
                                    palette(), static_cast<interop::render>(glyphs_.atlas_size()));
    }

    void build_scrollbar_quads()
    {
        const auto cell_height = frame_metrics_.ascent + frame_metrics_.descent + frame_metrics_.line_gap;
        scrollbar_quads_.begin_frame();
        renderer_scrollbar::append(scrollbar_quads_, glyphs_, scheme_, view_.alternate_active(),
                                   scroll_.scrollbar_state(frame_rows_, cell_height), scroll_.client_width(),
                                   scroll_.client_height(), interop::to_column_count(frame_columns_),
                                   interop::to_row_count(frame_rows_), frame_metrics_.advance, cell_height, dpi_,
                                   1.0f / static_cast<float>(glyphs_.atlas_size()), scroll_.scrollbar(),
                                   scroll_.arrow_pressed());
    }

    DWORD wait_timeout() const noexcept
    {
        return committed_.wait_timeout(config_, scroll_.pixels(), cursor_blink_origin_);
    }

    // 等待下一个唤醒信号。动画期间交给合成器时钟节拍驱动。
    // clock_driven 表示"本次唤醒本身就是时钟节拍"，调用方无需再对齐一次。
    // 返回 true 表示应当停止。
    bool wait_for_next_frame(DWORD timeout, bool &clock_driven)
    {
        if (scroll_.scrollbar().animation_active())
        {
            // 三个事件与时钟一起等：节拍到达返回 signaled/index==3，某个事件触发返回其索引。
            const auto result = win32::wait_for_compositor_clock(thread_host_.stop_event(), thread_host_.wake_event(),
                                                                 damage_event_, INFINITE);
            constexpr std::size_t animation_handles = 3;
            if (win32::compositor_tick(result, animation_handles))
            {
                // 节拍本身已经对齐，调用方不必再等一次时钟。
                clock_driven = true;
                return false;
            }
            clock_driven = false;
            return result.abandoned() || (result.signaled() && result.index == 0);
        }

        clock_driven = false;
        const auto wait = win32::wait_any(thread_host_.stop_event(), thread_host_.wake_event(), damage_event_, timeout);
        return wait.abandoned() || (wait.signaled() && wait.index == 0);
    }

    // 把下一次 Present 对齐到显示器刷新时刻（R3）。只有 stop 在等待集合里，
    // 避免消费掉 damage 信号：等待期间到达的新内容必须留给下一轮拉取。
    // 返回 true 表示应当停止。
    bool wait_for_refresh()
    {
        constexpr std::size_t refresh_handles = 1;
        const auto result = win32::wait_for_compositor_clock(thread_host_.stop_event(), INFINITE);
        if (win32::compositor_tick(result, refresh_handles))
        {
            LOG2("refresh aligned");
            return false;
        }
        return result.abandoned() || (result.signaled() && result.index == 0);
    }

    void include_dirty_rect(LONG left, LONG top, LONG right, LONG bottom)
    {
        left = std::clamp<LONG>(left, 0, static_cast<LONG>(frame_size_.width));
        top = std::clamp<LONG>(top, 0, static_cast<LONG>(frame_size_.height));
        right = std::clamp<LONG>(right, 0, static_cast<LONG>(frame_size_.width));
        bottom = std::clamp<LONG>(bottom, 0, static_cast<LONG>(frame_size_.height));
        if (left >= right || top >= bottom)
        {
            return;
        }
        if (!frame_dirty_valid())
        {
            frame_dirty_ = RECT{left, top, right, bottom};
            return;
        }
        frame_dirty_.left = std::min(frame_dirty_.left, left);
        frame_dirty_.top = std::min(frame_dirty_.top, top);
        frame_dirty_.right = std::max(frame_dirty_.right, right);
        frame_dirty_.bottom = std::max(frame_dirty_.bottom, bottom);
    }

    void include_cursor_extent(screen::coord position, const corehost::console::cursor_state &appearance)
    {
        if (!appearance.visible || position.x >= static_cast<std::int32_t>(frame_columns_) ||
            position.y >= static_cast<std::int32_t>(frame_rows_))
        {
            return;
        }
        include_dirty_rect(static_cast<LONG>(std::floor(static_cast<float>(position.x) * frame_metrics_.advance)),
                           static_cast<LONG>(std::floor(static_cast<float>(position.y) * frame_row_height_)),
                           static_cast<LONG>(std::ceil(static_cast<float>(position.x + 1) * frame_metrics_.advance)),
                           static_cast<LONG>(std::ceil(static_cast<float>(position.y + 1) * frame_row_height_)));
    }

    void compute_dirty_rect()
    {
        frame_dirty_ = {};
        if (scroll_.pixels() > 0.0)
        {
            include_dirty_rect(0, 0, static_cast<LONG>(frame_size_.width), static_cast<LONG>(frame_size_.height));
            return;
        }
        const bool full_content = frame_resized_ || frame_scroll_changed_ || frame_dpi_changed_ ||
                                  frame_focus_changed_ || frame_composition_changed_ || frame_text_blink_changed_ ||
                                  frame_redraw_requested_ || row_cache_.dirty_full();
        if (full_content)
        {
            include_dirty_rect(0, 0, static_cast<LONG>(frame_size_.width), static_cast<LONG>(frame_size_.height));
        }
        else if (frame_changed_)
        {
            for (const auto y : row_cache_.dirty_rows())
            {
                include_dirty_rect(0, static_cast<LONG>(std::floor(static_cast<float>(y) * frame_row_height_)),
                                   static_cast<LONG>(frame_size_.width),
                                   static_cast<LONG>(std::ceil(static_cast<float>(y + 1) * frame_row_height_)));
            }
        }
        if (frame_selection_changed_ && !full_content)
        {
            for (const auto y : selection_dirty_rows_)
            {
                include_dirty_rect(0, static_cast<LONG>(std::floor(static_cast<float>(y) * frame_row_height_)),
                                   static_cast<LONG>(frame_size_.width),
                                   static_cast<LONG>(std::ceil(static_cast<float>(y + 1) * frame_row_height_)));
            }
        }
        if (frame_cursor_changed_ || frame_blink_changed_)
        {
            include_cursor_extent(committed_.previous_cursor_position(), committed_.previous_cursor_appearance());
            include_cursor_extent(committed_.cursor_position(), committed_.cursor_appearance());
            include_cursor_extent(frame_cursor_position_, frame_cursor_appearance_);
        }
        if ((frame_scrollbar_visual_changed_ || frame_changed_) && !full_content)
        {
            // Scrollbar hover animation and new output can both change the
            // scrollbar geometry even when the scroll offset is stable.
            const auto scale = static_cast<float>(dpi_) / 96.0f;
            const auto bar_width = static_cast<LONG>(std::ceil(scrollbar::default_width * scale));
            include_dirty_rect(std::max<LONG>(0, static_cast<LONG>(frame_size_.width) - bar_width), 0,
                               static_cast<LONG>(frame_size_.width), static_cast<LONG>(frame_size_.height));
        }
        if (!frame_dirty_valid())
        {
            include_dirty_rect(0, 0, static_cast<LONG>(frame_size_.width), static_cast<LONG>(frame_size_.height));
        }
    }

    [[nodiscard]] bool frame_dirty_valid() const noexcept
    {
        return frame_dirty_.left < frame_dirty_.right && frame_dirty_.top < frame_dirty_.bottom;
    }

    std::optional<RECT> dirty_rect() const noexcept
    {
        if (frame_dirty_valid())
        {
            return frame_dirty_;
        }
        return std::nullopt;
    }

    bool update_scroll_view(renderer_view &view)
    {
        return scroll_.update(view, row_cache_, frame_rows_, frame_metrics_.advance, frame_row_height_, frame_resized_);
    }

    bool prepare_row_updates(renderer_view &view)
    {
        return row_cache_.prepare_updates(view);
    }

    void sample_frame(bool cursor_dirty, bool force_full_redraw)
    {
        const auto client_size = view_.client_size();
        if (client_size.width == 0 || client_size.height == 0)
        {
            win32::throw_last_error();
        }
        frame_size_ = client_size;
        const auto dpi = ::GetDpiForWindow(window_);
        frame_dpi_changed_ = dpi != 0 && dpi != dpi_;
        if (frame_dpi_changed_)
        {
            dpi_ = dpi;
            text_.set_size(config_.font.size * static_cast<float>(dpi_) / 96.0f);
            glyphs_.reset();
            cursor_dirty = true;
        }
        frame_metrics_ = text_.metrics();
        frame_row_height_ = frame_metrics_.ascent + frame_metrics_.descent + frame_metrics_.line_gap;

        const auto previous = force_full_redraw ? grid_dimensions{} : grid_size();
        frame_columns_ = previous.columns;
        frame_rows_ = previous.rows;

        frame_resized_ = false;
        const auto view_columns = static_cast<std::size_t>(view_.width());
        const auto view_rows = static_cast<std::size_t>(view_.height());
        if (force_full_redraw || view_columns != frame_columns_ || view_rows != frame_rows_)
        {
            LOG2("console resize old=%zux%zu new=%zux%zu", frame_columns_, frame_rows_, view_columns, view_rows);
            frame_columns_ = view_columns;
            frame_rows_ = view_rows;
            row_cache_.reset(frame_columns_, frame_rows_);
            frame_resized_ = true;
            grid_size_cache_.store(interop::pack_cell_extent(interop::to_cell_extent(view_columns, view_rows)),
                                   std::memory_order_release);
        }

        frame_scroll_changed_ = update_scroll_view(view_);
        if (!frame_scroll_changed_)
        {
            // While scrolled, row_cache contains history-composited rows. Live
            // viewport updates would overwrite those rows and make the content
            // jump back to the bottom.
            frame_changed_ = scroll_.pixels() > 0.0 ? false : prepare_row_updates(view_);
        }
        else
        {
            // Scrolling is represented by frame_scroll_changed_ and the
            // scrolled-row cache; it is not a content delta of the live
            // viewport.
            frame_changed_ = false;
        }

        frame_cursor_position_ = view_.cursor_position();
        frame_cursor_appearance_ = view_.cursor_appearance();
        LOG2("frame cursor view=(%d,%d) screen=%zux%zu", frame_cursor_position_.x, frame_cursor_position_.y,
             frame_columns_, frame_rows_);
        frame_selection_ = view_.selection();
        frame_composition_changed_ = committed_.composition_changed(view_.ime_composition());
        frame_focused_ = view_.has_focus();
        frame_scrollbar_hovered_ = view_.scrollbar_hovered();

        frame_cursor_changed_ =
            cursor_dirty || committed_.cursor_changed(frame_cursor_position_, frame_cursor_appearance_);
        frame_selection_changed_ = committed_.selection_changed(frame_selection_);
        frame_focus_changed_ = committed_.focus_changed(frame_focused_);
        frame_redraw_requested_ = redraw_requested_.exchange(false, std::memory_order_relaxed);
        const auto now = ::GetTickCount64();
        const auto blink_interval = std::max<std::uint64_t>(1, config_.cursor.blink_rate);
        if (frame_cursor_changed_ || frame_focus_changed_ || cursor_blink_origin_ == 0)
        {
            cursor_blink_origin_ = now;
        }
        const auto cursor_blink_phase = (now - cursor_blink_origin_) / blink_interval;
        frame_blink_on_ = !config_.cursor.blink || config_.cursor.blink_rate == 0 ||
                          (frame_focused_ && (cursor_blink_phase % 2 == 0));
        frame_blink_changed_ = committed_.blink_changed(frame_blink_on_);
        frame_text_blink_on_ = !config_.text.blink_enable || config_.cursor.blink_rate == 0 ||
                               (frame_focused_ && ((now / blink_interval) % 2 == 0));
        frame_text_blink_changed_ = committed_.text_blink_changed(frame_text_blink_on_);
    }

    void commit_frame_state()
    {
        const auto old_cursor_position = committed_.cursor_position();
        committed_.commit(frame_cursor_position_, frame_cursor_appearance_, frame_selection_, view_.ime_composition(),
                          frame_focused_, frame_blink_on_, frame_text_blink_on_);
        if (frame_cursor_changed_ &&
            (old_cursor_position.x != frame_cursor_position_.x || old_cursor_position.y != frame_cursor_position_.y))
        {
            LOG2("cursor moved from (%d,%d) to (%d,%d)", old_cursor_position.x, old_cursor_position.y,
                 frame_cursor_position_.x, frame_cursor_position_.y);
        }
        auto &scrollbar_visual = scroll_.scrollbar();
        const bool scrollbar_hover_changed = frame_scrollbar_hovered_ != scrollbar_visual.hovered();
        scrollbar_visual.set_hovered(frame_scrollbar_hovered_);
        const bool scrollbar_was_animating = scrollbar_visual.animation_active();
        const bool scrollbar_animating =
            scrollbar_visual.animate_expand(config_.accessibility.reduce_motion, scrollbar::expand_frames);
        frame_scrollbar_visual_changed_ = scrollbar_hover_changed || scrollbar_was_animating || scrollbar_animating;
        frame_only_blink_change_ =
            frame_blink_changed_ &&
            !(frame_changed_ || frame_resized_ || frame_scroll_changed_ || frame_cursor_changed_ ||
              frame_selection_changed_ || frame_scrollbar_visual_changed_ || frame_focus_changed_ ||
              frame_composition_changed_ || frame_text_blink_changed_ || frame_redraw_requested_ || frame_dpi_changed_);
    }

    [[nodiscard]] bool should_present() const noexcept
    {
        return frame_changed_ || frame_resized_ || frame_scroll_changed_ || frame_cursor_changed_ ||
               frame_selection_changed_ || frame_scrollbar_visual_changed_ || frame_focus_changed_ ||
               frame_composition_changed_ || frame_blink_changed_ || frame_text_blink_changed_ ||
               frame_redraw_requested_ || frame_dpi_changed_;
    }

    void mark_visible_images()
    {
        if (!config_.graphics.sixel)
        {
            return;
        }
        for (std::size_t y = 0; y < frame_rows_; ++y)
        {
            for (std::size_t x = 0; x < frame_columns_; ++x)
            {
                const auto &value = row_cache_.cell_at(x, y, frame_columns_);
                if (!value.has_image())
                {
                    continue;
                }
                const auto *fragment = view_.image_of(value);
                if (fragment != nullptr)
                {
                    glyphs_.mark_image_visible(fragment->image_id);
                }
            }
        }
    }

    d3d12ui::device_result present_frame()
    {
        if (const auto result = presenter_.resize(frame_size_); result != d3d12ui::device_result::success)
        {
            return result;
        }
        scroll_.set_client_size(frame_size_);

        if (frame_scroll_changed_)
        {
            row_cache_.apply_prepared_scrolled_rows(frame_columns_, frame_rows_);
        }
        else if (frame_changed_)
        {
            row_cache_.apply_prepared_updates(frame_columns_, frame_rows_);
        }
        incremental_scroll_ = prepare_incremental_scroll();
        if (frame_redraw_requested_ || frame_changed_)
        {
            LOG2("redraw rows: %zu %zu %zu %zu %zu changed=%d screen=%04x cell0=%04x",
                 row_cache_.row_nonspace(frame_columns_, 0), row_cache_.row_nonspace(frame_columns_, 1),
                 row_cache_.row_nonspace(frame_columns_, 2), row_cache_.row_nonspace(frame_columns_, 3),
                 row_cache_.row_nonspace(frame_columns_, frame_rows_ - 1), frame_changed_ ? 1 : 0,
                 view_.buffer().at(0, 0).primary(), row_cache_.cell_at(0, 0, frame_columns_).primary());
        }

        if (frame_only_blink_change_)
        {
            build_cursor_quads();
            mark_visible_images();
            return finish_present(
                presenter_.present_base(glyphs_, content_quads_, scrollbar_quads_, cursor_quads_, dirty_rect()));
        }
        else
        {
            glyphs_.set_shared_capacity(frame_columns_ * frame_rows_ * 2);
            const auto scalar_generation = glyphs_.scalar_cache_generation();
            const auto color_generation = glyphs_.color_generation();
            const bool scalar_cache_changed = scalar_generation != glyph_scalar_generation_;
            const bool color_cache_changed = color_generation != glyph_color_generation_;
            glyph_scalar_generation_ = scalar_generation;
            glyph_color_generation_ = color_generation;
            const bool glyph_reset = glyphs_.needs_reset() || scalar_cache_changed || color_cache_changed;
            const bool cursor_visual_changed = frame_cursor_changed_ || frame_blink_changed_;
            const bool base_changed = frame_resized_ || frame_scroll_changed_ || frame_dpi_changed_ ||
                                      frame_selection_changed_ || frame_focus_changed_ || frame_composition_changed_ ||
                                      frame_text_blink_changed_ || frame_redraw_requested_ || frame_changed_ ||
                                      frame_scrollbar_visual_changed_ || glyph_reset || cursor_visual_changed;
            const bool full_content = frame_resized_ || (frame_scroll_changed_ && !incremental_scroll_) ||
                                      frame_dpi_changed_ || frame_focus_changed_ || frame_composition_changed_ ||
                                      frame_text_blink_changed_ || frame_redraw_requested_ || row_cache_.dirty_full() ||
                                      glyph_reset;
            if (full_content)
            {
                build_content_quads(true, glyph_reset);
            }
            else if (frame_changed_ || frame_scroll_changed_)
            {
                // An incremental scroll is not a full content rebuild: only the
                // rows exposed by shift_rows() and the moved fractional tail
                // need to be repainted.
                build_content_quads(false, glyph_reset);
                if (frame_selection_changed_)
                {
                    build_selection_quads(selection_dirty_rows_);
                }
            }
            else if (frame_selection_changed_)
            {
                build_selection_quads(selection_dirty_rows_);
            }
            if (base_changed)
            {
                build_cursor_quads();
            }
            if (full_content || frame_scroll_changed_ || frame_scrollbar_visual_changed_ || frame_changed_)
            {
                build_scrollbar_quads();
            }
            if (base_changed)
            {
                LOG2("quads=%zu colorquads=%zu scrollf=%.3f",
                     content_quads_.text_count() + scrollbar_quads_.text_count() + cursor_quads_.text_count(),
                     content_quads_.color_count() + scrollbar_quads_.color_count() + cursor_quads_.color_count(),
                     scroll_.fraction());
                mark_visible_images();
                return finish_present(
                    presenter_.present_base(glyphs_, content_quads_, scrollbar_quads_, cursor_quads_, dirty_rect()));
            }
            return d3d12ui::device_result::success;
        }
    }

    d3d12ui::device_result finish_present(d3d12ui::device_result result)
    {
        if (result != d3d12ui::device_result::success)
        {
            return result;
        }
        last_scroll_row_ = scroll_.current_row();
        last_scroll_history_ = view_.history_size();
        last_scroll_fraction_ = scroll_.fraction();
        scroll_snapshot_valid_ = true;
#if COREHOST_LOG_LEVEL >= 2 && !defined(COREHOST_DISABLE_LOG)
        if (frame_scrollbar_visual_changed_)
        {
            const auto now = std::chrono::steady_clock::now();
            if (last_scrollbar_present_ != std::chrono::steady_clock::time_point{})
            {
                const auto elapsed = std::chrono::duration<float, std::milli>(now - last_scrollbar_present_).count();
                LOG2("scrollbar frame interval ms=%.2f dirty=(%ld,%ld,%ld,%ld)", elapsed, frame_dirty_.left,
                     frame_dirty_.top, frame_dirty_.right, frame_dirty_.bottom);
            }
            last_scrollbar_present_ = now;
        }
#endif
        LOG2("render done");
        publish_presented_scroll();
        return d3d12ui::device_result::success;
    }

    void publish_presented_scroll()
    {
        const auto cell_height = frame_metrics_.ascent + frame_metrics_.descent + frame_metrics_.line_gap;
        const auto scrollbar_width = scrollbar::default_width * static_cast<float>(dpi_) / 96.0f;
        const auto content_width = std::max(1.0f, static_cast<float>(frame_size_.width) - scrollbar_width);
        const auto layout = cell_grid_layout::make(frame_metrics_.advance, cell_height, content_width,
                                                   static_cast<float>(frame_size_.height));
        std::unique_lock lock{presented_scroll_lock_};
        const auto current_row = scroll_.current_row();
        const auto history = scroll_.history_size();
        assert(current_row <= std::numeric_limits<interop::virtual_row_index>::max());
        assert(history <= std::numeric_limits<interop::history_row_count>::max());
        presented_scroll_ = {.row = static_cast<interop::virtual_row_index>(current_row),
                             .history = static_cast<interop::history_row_count>(history)};
        const auto dip_scale = 96.0f / static_cast<float>(dpi_);
        presented_advance_ = layout.cell_width() * dip_scale;
        presented_line_height_ = layout.cell_height() * dip_scale;
        presented_content_width_ = content_width * dip_scale;
        presented_height_ = static_cast<float>(frame_size_.height) * dip_scale;
        if (!initial_grid_published_)
        {
            initial_grid_published_ = true;
            thread_host_.notify_grid();
        }
    }

    void run()
    {
        LOG2("render thread start");
        if (presenter_.initialize(window_, text_, config_.font, palette()) != d3d12ui::device_result::success)
        {
            LOG2("renderer initialization failed; closing window");
            thread_host_.request_stop();
            thread_host_.stop_event().set();
            (void)::PostMessageW(window_, WM_CLOSE, 0, 0);
            return;
        }
        LOG2("render initialized");
        LOG2("render first frame");
        bool cursor_dirty = true;
        bool first_frame = true;
        bool force_full_redraw = false;
        bool clock_driven = false;
        bool device_lost = false;

        for (;;)
        {
            if (thread_host_.stop_requested())
            {
                break;
            }

            if (presenter_.take_full_redraw())
            {
                force_full_redraw = true;
            }

            auto timeout = wait_timeout();
            if (first_frame)
            {
                timeout = 0;
                first_frame = false;
            }

            if (wait_for_next_frame(timeout, clock_driven))
            {
                break;
            }

            if (pending_dark_set_.exchange(false, std::memory_order_acquire))
            {
                const auto dark = pending_dark_.load(std::memory_order_relaxed);
                scheme_ = corehost::renderer_config::select_scheme(config_.color, dark);
                presenter_.set_palette(scheme_.palette);
                force_full_redraw = true;
                LOG2("renderer color scheme dark=%d", dark ? 1 : 0);
            }

            // 拉取模型：先等信号、再取状态，保证本次渲染的就是刚到达的内容。
            // （原先在等待之前拉取，会把每一帧的显示推迟一个事件。）
            // 更新镜像时持独占镜像锁，避免 UIA 读到写了一半的行。
            bool pulled{};
            {
                std::unique_lock<win32::srwlock> mirror_guard{mirror_lock_};
                pulled = provider_.provide(view_);
            }
            if (pulled)
            {
                cursor_dirty = true;
            }

            sample_frame(cursor_dirty, force_full_redraw);
            force_full_redraw = false;
            commit_frame_state();
            if (frame_selection_changed_)
            {
                selection_dirty_rows_.clear();
                selection_dirty_marked_.assign(frame_rows_, 0);
                mark_selection_rows(committed_.previous_selection());
                mark_selection_rows(frame_selection_);
            }
            compute_dirty_rect();
            cursor_dirty = false;

            if (!should_present())
            {
                continue;
            }

            // R3：把 Present 对齐到显示器刷新时刻。滚动条动画那条路径的唤醒
            // 本身已经由合成器时钟驱动，不再重复等待。
            if (!clock_driven && wait_for_refresh())
            {
                break;
            }

#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
            const auto frame_start = std::chrono::steady_clock::now();
#endif
            const auto present_result = present_frame();
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
            const auto frame_ms =
                std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - frame_start).count();
            LOG2("present_frame total=%.3f scrollbar=%d", frame_ms, frame_scrollbar_visual_changed_ ? 1 : 0);
#endif
            if (present_result != d3d12ui::device_result::success)
            {
                if (present_result != d3d12ui::device_result::device_lost)
                {
                    LOG2("present failed result=%u; closing window", static_cast<unsigned>(present_result));
                    thread_host_.request_stop();
                    thread_host_.stop_event().set();
                    (void)::PostMessageW(window_, WM_CLOSE, 0, 0);
                    break;
                }
                LOG2("device lost detected");
                device_lost = true;
                if (!presenter_.recover_device(window_, text_, glyphs_, config_.font, palette(),
                                               thread_host_.stop_event()))
                {
                    LOG2("device lost recovery exhausted; closing window");
                    thread_host_.request_stop();
                    thread_host_.stop_event().set();
                    (void)::PostMessageW(window_, WM_CLOSE, 0, 0);
                    break;
                }
                device_lost = false;
                cursor_dirty = true;
                first_frame = true;
            }
        }

        if (device_lost)
        {
            presenter_.reset();
        }
        else
        {
            const auto shutdown_result = presenter_.shutdown();
            if (shutdown_result != d3d12ui::device_result::success)
            {
                LOG2("renderer shutdown wait failed result=%u", static_cast<unsigned>(shutdown_result));
            }
        }
    }
    [[nodiscard]] const config::console_palette &palette() const noexcept
    {
        return scheme_.palette;
    }

    // Immutable inputs and window lifetime.
    const config::corehost_config &config_;
    config::color_scheme scheme_;

    // UI 线程请求的明暗切换；渲染线程在帧首应用，避免数据竞争。
    std::atomic_bool pending_dark_{true};
    std::atomic_bool pending_dark_set_{};
    Provider &provider_;
    HWND window_{};
    UINT dpi_{96};
    win32::event_view damage_event_{};

    // Rendering resources.
    renderer_presenter presenter_;
    uitext::text_engine text_;
    renderer_glyph_cache glyphs_{text_};
    renderer_thread_host thread_host_;

    // Retained mirror and per-row render state.
    renderer_view view_{interop::cell_extent{1, 1}};
    renderer_committed_frame committed_;
    renderer_scroll_state scroll_;
    renderer_row_cache row_cache_;
    renderer_row_quad_cache row_quads_;
    renderer_quad_cache content_quads_;
    renderer_quad_cache cursor_quads_;
    renderer_quad_cache scrollbar_quads_;
    renderer_grid_painter grid_painter_;
    std::vector<interop::row_count> transient_rows_;

    // Current frame geometry and sampled input.
    interop::window_extent frame_size_{};
    uitext::cell_metrics frame_metrics_{};
    interop::scroll_render frame_row_height_{};
    std::size_t frame_columns_{};
    std::size_t frame_rows_{};
    screen::coord frame_cursor_position_{};
    corehost::console::cursor_state frame_cursor_appearance_{};
    corehost::console::selection_range frame_selection_{};
    bool frame_focused_{};
    bool frame_scrollbar_hovered_{};

    // Current frame change flags.
    bool frame_changed_{};
    bool frame_dpi_changed_{};
    bool frame_resized_{};
    bool frame_scroll_changed_{};
    bool frame_cursor_changed_{};
    bool frame_selection_changed_{};
    bool frame_focus_changed_{};
    bool frame_composition_changed_{};
    bool frame_redraw_requested_{};
    bool frame_blink_on_{};
    bool frame_text_blink_on_{};
    bool frame_blink_changed_{};
    bool frame_text_blink_changed_{};
    bool frame_scrollbar_visual_changed_{};
    bool frame_only_blink_change_{};
    RECT frame_dirty_{};

    // Incremental scroll sampling.
    bool scroll_snapshot_valid_{};
    bool incremental_scroll_{};
    std::size_t last_scroll_row_{};
    std::size_t last_scroll_history_{};
    interop::render last_scroll_fraction_{};
    std::vector<interop::row_count> scroll_dirty_rows_;
    std::uint64_t cursor_blink_origin_{};

    // Glyph generation tracking.
    bool initial_grid_published_{};
    std::uint64_t glyph_scalar_generation_{};
    std::uint64_t glyph_color_generation_{};

    // Selection repaint scratch.
    std::vector<interop::row_count> selection_dirty_rows_;
    std::vector<std::uint8_t> selection_dirty_marked_;

#if COREHOST_LOG_LEVEL >= 2 && !defined(COREHOST_DISABLE_LOG)
    // Last scrollbar-only presentation timestamp used by the frame log.
    std::chrono::steady_clock::time_point last_scrollbar_present_{};
#endif

    // Published to the UI thread under presented_scroll_lock_. Cell metrics and
    // extents are stored in DIPs so a resize can be measured at the current DPI
    // without publishing a second DPI snapshot.
    scroll_snapshot presented_scroll_{};
    interop::render presented_advance_{1.0f};
    interop::render presented_line_height_{1.0f};
    interop::render presented_content_width_{1.0f};
    interop::render presented_height_{1.0f};

    // Published grid size. Packed into one atomic so the UI thread can read it
    // without blocking the renderer.
    static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
    std::atomic<std::uint32_t> grid_size_cache_{};

    // Locking and wakeup state.
    // UIA reads view_ through mirror_lock(); the renderer writes it exclusively
    // while applying provider updates.
    win32::srwlock mirror_lock_;
    // Protects the presented_scroll_/presented_* layout snapshot read by UI
    // and UIA on other threads.
    win32::srwlock presented_scroll_lock_;
    std::atomic_bool redraw_requested_{};
};

} // namespace corehost::window

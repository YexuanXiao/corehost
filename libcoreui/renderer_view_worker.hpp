#pragma once

#include "cell_atlas.hpp"
#include "utility/abi_string.hpp"
#include "utility/log.hpp"
#include "utility/raw_buffer.hpp"
#include "color_cell_atlas.hpp"
#include "config.hpp"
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
#include "renderer_scrollbar_renderer.hpp"
#include "renderer_overlay_quads.hpp"
#include "renderer_presenter.hpp"
#include "renderer_atlas_submit.hpp"
#include "renderer_device_recovery.hpp"
#include "renderer_wait_timeout.hpp"
#include "console_config.hpp"
#include "console_theme.hpp"
#include "scrollbar.hpp"
#include "d3d12_window_renderer.hpp"
#include "text_engine.hpp"
#include "win32/composition_clock.hpp"
#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/srwlock.hpp"
#include <cstdint>
#include <mutex>
#include "win32/thread.hpp"

#include <Windows.h>

#include <algorithm>
#include <cassert>
#include <functional>
#include <limits>
#include <array>
#include <flat_map>
#include <flat_set>
#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace corehost::window
{
using namespace quad_utils;
using namespace renderer_config;

// Owns the renderer, text engine and atlas. It samples console damage on
// compositor clock ticks and presents only when something changed.
template <typename Provider>
class renderer_view_worker
{
  public:
    renderer_view_worker(const config::corehost_config &config, Provider &source, win32::handle_view damage_event)
        : config_{config}, scheme_{select_scheme(config.color, true)}, provider_{source}, damage_event_{damage_event},
          text_{config}, grid_painter_{config_, scheme_, view_, row_cache_, glyphs_, scroll_, presenter_}
    {
    }

    ~renderer_view_worker()
    {
        stop();
    }

    renderer_view_worker(const renderer_view_worker &) = delete;
    renderer_view_worker &operator=(const renderer_view_worker &) = delete;

    void set_transparent_background(bool transparent) noexcept
    {
        presenter_.set_transparent(transparent);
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

    void scroll_by_rows(double rows) noexcept
    {
        scroll_.request_rows(rows);
        thread_host_.wake();
    }

    void set_scroll_row(std::size_t history_row) noexcept
    {
        scroll_.request_row(history_row);
        thread_host_.wake();
    }

    void request_redraw() noexcept
    {
        redraw_requested_.store(true, std::memory_order_relaxed);
        thread_host_.wake();
    }

    struct grid_dimensions
    {
        std::size_t columns{};
        std::size_t rows{};
    };

    [[nodiscard]] grid_dimensions grid_size()
    {
        std::unique_lock lock{grid_size_lock_};
        return grid_size_cache_;
    }

    [[nodiscard]] std::size_t grid_rows()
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
        std::size_t row{};
        std::size_t history{};
    };

    [[nodiscard]] scroll_snapshot presented_scroll()
    {
        std::unique_lock lock{presented_scroll_lock_};
        return presented_scroll_;
    }

    [[nodiscard]] cell_grid_layout presented_layout()
    {
        std::unique_lock lock{presented_scroll_lock_};
        return cell_grid_layout::make(presented_advance_, presented_line_height_, presented_content_width_,
                                      presented_height_);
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

    void stop()
    {
        thread_host_.stop();
    }

  private:
    static DWORD WINAPI thread_entry(LPVOID self)
    {
        static_cast<renderer_view_worker *>(self)->run();
        return 0;
    }

    void build_content_quads(bool force_full)
    {
        const renderer_grid_painter::frame frame{
            .columns = frame_columns_,
            .rows = frame_rows_,
            .hovered_hyperlink = hovered_hyperlink_,
            .composition = committed_.composition(),
            .composition_x = committed_.composition_x(),
            .composition_y = committed_.composition_y(),
            .text_blink_on = committed_.text_blink_on(),
            .metrics = frame_metrics_,
        };
        glyphs_.set_shared_capacity(frame_columns_ * frame_rows_);
        const bool rebuild_all = force_full || row_quads_.size() != frame_rows_ || glyphs_.needs_reset();
        if (rebuild_all)
        {
            row_quads_.reset(frame_rows_);
        }
        else
        {
            row_cache_.mark_rows_dirty(transient_rows_);
        }
        grid_painter_.begin_frame(frame, rebuild_all);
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
        LOG2("content quads full=%d rows=%zu rowquads=%zu dirty=%zu dirtyfull=%d changed=%d content=%zu view0=%04x",
             rebuild_all ? 1 : 0, frame_rows_, row_quads_.size(), row_cache_.dirty_rows().size(),
             row_cache_.dirty_full() ? 1 : 0, frame_changed_ ? 1 : 0, content_quads_.text_count(),
             view_.buffer().at(0, 0).primary());
        committed_.update_blinking_text(rebuild_all, any_blinking);
        row_cache_.clear_dirty_rows();
    }

    void build_cursor_quads()
    {
        cursor_quads_.begin_frame();
        if (!committed_.cursor_visible(scroll_.pixels()))
        {
            return;
        }
        overlay::append_cursor_quad(cursor_quads_, committed_.cursor(), config_.cursor, row_cache_.cells(),
                                    row_cache_.styles(), frame_columns_, frame_rows_, frame_metrics_.advance,
                                    frame_metrics_.ascent + frame_metrics_.descent + frame_metrics_.line_gap, scheme_,
                                    palette(), static_cast<float>(glyphs_.atlas_size()));
    }

    void build_scrollbar_quads()
    {
        const auto cell_height = frame_metrics_.ascent + frame_metrics_.descent + frame_metrics_.line_gap;
        scrollbar_quads_.begin_frame();
        renderer_scrollbar::append(scrollbar_quads_, glyphs_, palette(), view_.alternate_active(),
                                   scroll_.scrollbar_state(frame_rows_, cell_height), scroll_.client_width(),
                                   scroll_.client_height(), frame_columns_, frame_rows_, frame_metrics_.advance,
                                   cell_height, dpi_, 1.0f / static_cast<float>(glyphs_.atlas_size()),
                                   scroll_.scrollbar(), scroll_.arrow_pressed());
    }

    void compose_base_quads()
    {
        quads_.begin_frame();
        quads_.append(content_quads_);
        quads_.append(scrollbar_quads_);
        quads_.append(cursor_quads_);
    }

    DWORD wait_timeout() const noexcept
    {
        return committed_.wait_timeout(config_, scroll_.pixels());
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
        left = std::clamp<LONG>(left, 0, static_cast<LONG>(frame_width_));
        top = std::clamp<LONG>(top, 0, static_cast<LONG>(frame_height_));
        right = std::clamp<LONG>(right, 0, static_cast<LONG>(frame_width_));
        bottom = std::clamp<LONG>(bottom, 0, static_cast<LONG>(frame_height_));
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

    void include_cursor_extent(const renderer_cursor &value)
    {
        if (!value.appearance.visible || value.position.x >= static_cast<std::int32_t>(frame_columns_) ||
            value.position.y >= static_cast<std::int32_t>(frame_rows_))
        {
            return;
        }
        include_dirty_rect(
            static_cast<LONG>(std::floor(static_cast<float>(value.position.x) * frame_metrics_.advance)),
            static_cast<LONG>(std::floor(static_cast<float>(value.position.y) * frame_row_height_)),
            static_cast<LONG>(std::ceil(static_cast<float>(value.position.x + 1) * frame_metrics_.advance)),
            static_cast<LONG>(std::ceil(static_cast<float>(value.position.y + 1) * frame_row_height_)));
    }

    void compute_dirty_rect()
    {
        frame_dirty_ = {};
        if (scroll_.pixels() > 0.0)
        {
            include_dirty_rect(0, 0, static_cast<LONG>(frame_width_), static_cast<LONG>(frame_height_));
            return;
        }
        const bool full_content = frame_resized_ || frame_scroll_changed_ || frame_dpi_changed_ ||
                                  frame_selection_changed_ || frame_focus_changed_ || frame_composition_changed_ ||
                                  frame_text_blink_changed_ || frame_redraw_requested_ || row_cache_.dirty_full();
        if (full_content)
        {
            include_dirty_rect(0, 0, static_cast<LONG>(frame_width_), static_cast<LONG>(frame_height_));
        }
        else if (frame_changed_)
        {
            for (const auto y : row_cache_.dirty_rows())
            {
                include_dirty_rect(0, static_cast<LONG>(std::floor(static_cast<float>(y) * frame_row_height_)),
                                   static_cast<LONG>(frame_width_),
                                   static_cast<LONG>(std::ceil(static_cast<float>(y + 1) * frame_row_height_)));
            }
        }
        if (frame_cursor_changed_ || frame_blink_changed_)
        {
            // 旧光标必须用"上一帧实际画出的位置"，而不是 cursor_：
            // commit_frame_state() 已经把 cursor_ 更新成本帧的新位置，
            // 用它会让旧位置的残影永远不被重绘。
            include_cursor_extent(committed_.previous_cursor());
            include_cursor_extent(committed_.cursor());
            include_cursor_extent(frame_cursor_);
        }
        if (frame_scrollbar_visual_changed_ && !full_content)
        {
            const auto scale = static_cast<float>(dpi_) / 96.0f;
            const auto bar_width = static_cast<LONG>(std::ceil(scrollbar::default_width * scale));
            include_dirty_rect(std::max<LONG>(0, static_cast<LONG>(frame_width_) - bar_width), 0,
                               static_cast<LONG>(frame_width_), static_cast<LONG>(frame_height_));
        }
        if (!frame_dirty_valid())
        {
            include_dirty_rect(0, 0, static_cast<LONG>(frame_width_), static_cast<LONG>(frame_height_));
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
        return scroll_.update(view, row_cache_, frame_rows_, frame_metrics_.advance,
                              static_cast<double>(frame_row_height_), frame_resized_);
    }

    bool prepare_row_updates(renderer_view &view)
    {
        return row_cache_.prepare_updates(view);
    }

    void sample_frame(bool cursor_dirty, bool force_full_redraw)
    {
        frame_width_ = view_.client_width();
        frame_height_ = view_.client_height();
        if (frame_width_ == 0 || frame_height_ == 0)
        {
            win32::throw_last_error();
        }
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
        const auto scrollbar_width = scrollbar::default_width * static_cast<float>(dpi) / 96.0f;
        const auto content_width = std::max(1.0f, static_cast<float>(frame_width_) - scrollbar_width);
        const auto desired_columns =
            std::max<std::size_t>(1, static_cast<std::size_t>(content_width / frame_metrics_.advance));
        const auto desired_rows = std::max<std::size_t>(
            1, static_cast<std::size_t>(static_cast<float>(frame_height_) /
                                        (frame_metrics_.ascent + frame_metrics_.descent + frame_metrics_.line_gap)));

        frame_resized_ = false;
        if (force_full_redraw || desired_columns != frame_columns_ || desired_rows != frame_rows_)
        {
            LOG2("console resize old=%zux%zu new=%zux%zu", frame_columns_, frame_rows_, desired_columns, desired_rows);
            view_.resize(desired_columns, desired_rows);
            frame_columns_ = desired_columns;
            frame_rows_ = desired_rows;
            {
                std::unique_lock lock{grid_size_lock_};
                grid_size_cache_ = {desired_columns, desired_rows};
            }
            thread_host_.notify_grid();
            row_cache_.reset(frame_columns_, frame_rows_);
            frame_resized_ = true;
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
            frame_changed_ = true;
        }

        frame_cursor_ = view_.cursor;
        frame_selection_ = view_.selection();
        frame_composition_changed_ = committed_.composition_changed(view_.ime_composition());
        frame_focused_ = view_.has_focus();
        frame_scrollbar_hovered_ = view_.scrollbar_hovered();

        frame_cursor_changed_ = cursor_dirty || committed_.cursor_changed(frame_cursor_);
        frame_selection_changed_ = committed_.selection_changed(frame_selection_);
        frame_focus_changed_ = committed_.focus_changed(frame_focused_);
        frame_redraw_requested_ = redraw_requested_.exchange(false, std::memory_order_relaxed);
        const auto now = ::GetTickCount64();
        const auto blink_interval = std::max<std::uint64_t>(1, config_.cursor.blink_rate);
        frame_blink_on_ = !config_.cursor.blink || config_.cursor.blink_rate == 0 ||
                          (frame_focused_ && ((now / blink_interval) % 2 == 0));
        frame_blink_changed_ = committed_.blink_changed(frame_blink_on_);
        frame_text_blink_on_ = !config_.text.blink_enable || config_.cursor.blink_rate == 0 ||
                               (frame_focused_ && ((now / blink_interval) % 2 == 0));
        frame_text_blink_changed_ = committed_.text_blink_changed(frame_text_blink_on_);
    }

    void commit_frame_state()
    {
        const auto old_cursor = committed_.cursor();
        committed_.commit(frame_cursor_, frame_selection_, view_.ime_composition(), frame_focused_, frame_blink_on_,
                          frame_text_blink_on_);
        if (frame_cursor_changed_ &&
            (old_cursor.position.x != frame_cursor_.position.x || old_cursor.position.y != frame_cursor_.position.y))
        {
            LOG2("cursor moved from (%d,%d) to (%d,%d)", old_cursor.position.x, old_cursor.position.y,
                 frame_cursor_.position.x, frame_cursor_.position.y);
        }
        auto &scrollbar_visual = scroll_.scrollbar();
        scrollbar_visual.set_hovered(frame_scrollbar_hovered_);
        const bool scrollbar_was_animating = scrollbar_visual.animation_active();
        const bool scrollbar_hover_changed = frame_scrollbar_hovered_ != scrollbar_visual.hovered();
        const bool scrollbar_animating =
            scrollbar_visual.animate_expand(config_.accessibility.reduce_motion, scrollbar::expand_frames);
        frame_scrollbar_visual_changed_ = scrollbar_hover_changed || scrollbar_was_animating || scrollbar_animating;
        frame_only_blink_change_ =
            frame_blink_changed_ &&
            !(frame_changed_ || frame_resized_ || frame_cursor_changed_ || frame_selection_changed_ ||
              frame_scrollbar_visual_changed_ || frame_focus_changed_ || frame_composition_changed_ ||
              frame_text_blink_changed_ || frame_redraw_requested_ || frame_dpi_changed_);
    }

    [[nodiscard]] bool should_present() const noexcept
    {
        return frame_changed_ || frame_resized_ || frame_cursor_changed_ || frame_selection_changed_ ||
               frame_scrollbar_visual_changed_ || frame_focus_changed_ || frame_composition_changed_ ||
               frame_blink_changed_ || frame_text_blink_changed_ || frame_redraw_requested_ || frame_dpi_changed_;
    }

    d3d12ui::device_result present_frame()
    {
        presenter_.resize(frame_width_, frame_height_);
        scroll_.set_client_size(static_cast<float>(frame_width_), static_cast<float>(frame_height_));

        if (frame_scroll_changed_)
        {
            row_cache_.apply_prepared_scrolled_rows(frame_columns_, frame_rows_);
        }
        else if (frame_changed_)
        {
            row_cache_.apply_prepared_updates(frame_columns_, frame_rows_);
        }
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
            compose_base_quads();
            // 闪烁帧只改光标区域：提交 compute_dirty_rect() 算出的脏矩形，
            // 而不是整个窗口（原先传 nullopt，每次都全窗口 Present）。
            return finish_present(presenter_.present_base(glyphs_, quads_, dirty_rect()));
        }
        else
        {
            glyphs_.set_shared_capacity(frame_columns_ * frame_rows_);
            const bool glyph_reset = glyphs_.needs_reset();
            const bool transient_refresh = !transient_rows_.empty();
            const bool base_changed = frame_resized_ || frame_scroll_changed_ || frame_dpi_changed_ ||
                                      frame_selection_changed_ || frame_focus_changed_ || frame_composition_changed_ ||
                                      frame_text_blink_changed_ || frame_redraw_requested_ || frame_changed_ ||
                                      frame_scrollbar_visual_changed_ || glyph_reset || transient_refresh;
            const bool full_content = frame_resized_ || frame_scroll_changed_ || frame_dpi_changed_ ||
                                      frame_selection_changed_ || frame_focus_changed_ || frame_composition_changed_ ||
                                      frame_text_blink_changed_ || frame_redraw_requested_ || row_cache_.dirty_full() ||
                                      glyph_reset;
            if (full_content)
            {
                build_content_quads(true);
            }
            else if (frame_changed_ || transient_refresh)
            {
                build_content_quads(false);
            }
            if (base_changed || frame_cursor_changed_ || frame_blink_changed_)
            {
                build_cursor_quads();
            }
            if (full_content || frame_scrollbar_visual_changed_)
            {
                build_scrollbar_quads();
            }
            if (base_changed)
            {
                compose_base_quads();
                LOG2("quads=%zu colorquads=%zu scrollf=%.3f", quads_.text_count(), quads_.color_count(),
                     scroll_.fraction());
                return finish_present(presenter_.present_base(glyphs_, quads_, dirty_rect()));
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
        LOG2("render done");
        publish_presented_scroll();
        return d3d12ui::device_result::success;
    }

    void publish_presented_scroll()
    {
        const auto cell_height = frame_metrics_.ascent + frame_metrics_.descent + frame_metrics_.line_gap;
        const auto scrollbar_width = scrollbar::default_width * static_cast<float>(dpi_) / 96.0f;
        const auto content_width = std::max(1.0f, static_cast<float>(frame_width_) - scrollbar_width);
        const auto layout = cell_grid_layout::make(frame_metrics_.advance, cell_height, content_width,
                                                   static_cast<float>(frame_height_));
        std::unique_lock lock{presented_scroll_lock_};
        presented_scroll_ = {.row = scroll_.current_row(), .history = scroll_.history_size()};
        presented_advance_ = layout.cell_width();
        presented_line_height_ = layout.cell_height();
        presented_content_width_ = content_width;
        presented_height_ = static_cast<float>(frame_height_);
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

            const auto present_result = present_frame();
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
                if (!presenter_.recover_device(window_, text_, glyphs_, config_.font, palette(),
                                               thread_host_.stop_event()))
                {
                    LOG2("device lost recovery exhausted; closing window");
                    thread_host_.request_stop();
                    thread_host_.stop_event().set();
                    (void)::PostMessageW(window_, WM_CLOSE, 0, 0);
                    break;
                }
                cursor_dirty = true;
                first_frame = true;
            }
        }

        presenter_.reset();
    }
    [[nodiscard]] const config::console_palette &palette() const noexcept
    {
        return scheme_.palette;
    }

    const config::corehost_config &config_;
    const config::color_scheme &scheme_;
    Provider &provider_;
    HWND window_{};
    UINT dpi_ = 96;
    renderer_presenter presenter_;

    uitext::text_engine text_;
    renderer_glyph_cache glyphs_{text_};
    renderer_thread_host thread_host_;

    renderer_view view_{1, 1};
    renderer_committed_frame committed_;
    renderer_scroll_state scroll_;
    renderer_row_cache row_cache_;
    std::vector<std::size_t> transient_rows_;
    renderer_row_quad_cache row_quads_;
    renderer_quad_cache content_quads_;
    renderer_quad_cache cursor_quads_;
    renderer_quad_cache scrollbar_quads_;
    renderer_quad_cache quads_;
    renderer_grid_painter grid_painter_;
    screen::cell_hyperlink hovered_hyperlink_{screen::no_cell_hyperlink};

    // Working set of the frame currently being sampled.
    UINT frame_width_{};
    UINT frame_height_{};
    uitext::cell_metrics frame_metrics_{};
    float frame_row_height_{};
    std::size_t frame_columns_{};
    std::size_t frame_rows_{};
    renderer_cursor frame_cursor_{};
    corehost::console::selection_range frame_selection_{};
    bool frame_dpi_changed_{};
    bool frame_resized_{};
    bool frame_scroll_changed_{};
    bool frame_changed_{};
    bool frame_focused_{};
    bool frame_scrollbar_hovered_{};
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

    scroll_snapshot presented_scroll_{};
    float presented_advance_{1.0f};
    float presented_line_height_{1.0f};
    float presented_content_width_{1.0f};
    float presented_height_{1.0f};

    grid_dimensions grid_size_cache_{};

    // Published to the UI thread. mirrored_lock_ covers the renderer mirror;
    // presented_scroll_lock_ covers the scroll/layout snapshot.
    win32::srwlock mirror_lock_;
    win32::srwlock presented_scroll_lock_;
    // UI-thread inputs consumed by the renderer thread.
    win32::srwlock grid_size_lock_;
    std::atomic_bool redraw_requested_{};
    win32::handle_view damage_event_{};
};

} // namespace corehost::window

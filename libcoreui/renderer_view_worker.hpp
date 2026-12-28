#pragma once

#include "libuitext/cell_atlas.hpp"
#include "libinterop/cell_geometry.hpp"
#include "common/utility/abi_string.hpp"
#include "common/utility/log.hpp"
#include "common/utility/raw_buffer.hpp"
#include "libuitext/color_cell_atlas.hpp"
#include "libconfig/config.hpp"
#include "renderer_frame_state.hpp"
#include "renderer_content_surface.hpp"
#include "renderer_composition_state.hpp"
#include "renderer_view.hpp"
#include "renderer_row_cache.hpp"
#include "renderer_row_quad_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "renderer_quad_utils.hpp"
#include "renderer_content_window.hpp"
#include "renderer_content_damage.hpp"
#include "renderer_content_painter.hpp"
#include "renderer_cursor_state.hpp"
#include "renderer_selection_state.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_grid_painter.hpp"
#include "renderer_thread_host.hpp"
#include "window_scroll_snapshot.hpp"
#include "renderer_scrollbar_state.hpp"
#include "renderer_overlay_painter.hpp"
#include "renderer_presenter.hpp"
#include "renderer_blink_timer.hpp"
#include "libconfig/console_config.hpp"
#include "console_theme.hpp"
#include "libscrollbar/scrollbar.hpp"
#include "libd3d12ui/d3d12_window_renderer.hpp"
#include "libuitext/text_engine.hpp"
#include "libinterop/virtual_geometry.hpp"
#include "libinterop/window_geometry.hpp"
#include "libinterop/window_geometry_calculations.hpp"
#include "common/win32/composition_clock.hpp"
#include "common/win32/event.hpp"
#include "common/win32/handle.hpp"
#include "common/win32/wait.hpp"
#include <cstdint>
#include <chrono>
#include "common/win32/thread.hpp"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <functional>
#include <limits>
#include <array>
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
        : config_{config}, scheme_{select_color_scheme(config, true)}, provider_{source}, damage_event_{damage_event},
          text_{config}, initial_metrics_{text_.metrics()}, view_{interop::cell_extent{1, 1}}
    {
    }

    renderer_view_worker(const renderer_view_worker &) = delete;
    renderer_view_worker &operator=(const renderer_view_worker &) = delete;

    // 仅唤醒渲染线程；调用方负责把状态写到 renderer 会拉取的 UI-owned 对象中。
    void wake() noexcept
    {
        thread_host_.wake();
    }

    // 窗口线程写入期望的 GPU 生命周期状态；实际释放/重建在 renderer 线程执行。
    void set_window_minimized(bool minimized) noexcept
    {
        if (!config_.render.suspend_gpu_on_minimize)
        {
            return;
        }
        window_minimized_.store(minimized, std::memory_order_release);
        thread_host_.wake();
    }

    [[nodiscard]] bool window_minimized() const noexcept
    {
        return window_minimized_.load(std::memory_order_acquire);
    }

    // 等首帧初始化完成。渲染线程初始化失败时会置位 stop_event 而不是 grid_event，
    // 所以这里必须同时等两者，否则调用方会永久挂住。
    // 返回 true 表示首帧已就绪，false 表示渲染器在首帧之前就停了。
    bool wait_for_initial_grid()
    {
        const auto wait = win32::wait_any(thread_host_.grid_event(), thread_host_.stop_event(), INFINITE);
        if (wait.signaled() && wait.index == 0)
        {
            LOG2("initial frame ready");
            return true;
        }
        LOG2("renderer stopped before reporting an initial frame");
        return false;
    }

    // One-time initial renderer state published before the render thread starts.
    // This is the only renderer state UI reads directly.
    [[nodiscard]] uitext::cell_metrics initial_metrics() const noexcept
    {
        return initial_metrics_;
    }

    void start(HWND window, UINT dpi, interop::window_extent client_extent)
    {
        assert(window != nullptr);
        window_ = window;
        assert(dpi != 0);
        initial_dpi_ = dpi;
        assert(client_extent.width > 0 && client_extent.height > 0);
        initial_client_extent_ = client_extent;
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

    [[nodiscard]] d3d12ui::content_view_state composition_content_view() const noexcept
    {
        return content_painter_.make_content_view(content_window_, frame_size_);
    }

    d3d12ui::device_result present_overlay_state(bool content_geometry_changed)
    {
        const auto result = overlay_painter_.present_on_frame(
            presenter_, glyphs_, view_, scroll_snapshot_, scrollbar_visual_, scheme_, frame_size_, view_.dpi(),
            frame_rows_, content_geometry_changed, composition_content_view());
        return result;
    }

    void update_scrollbar_state()
    {
        scrollbar_visual_.update_on_frame(
            view_.alternate_active(), view_.scrollbar_hovered(), config_.accessibility.reduce_motion,
            scrollbar::expand_frames, frame_size_, view_.dpi(),
            interop::scroll_total_rows(scroll_snapshot_.history, frame_rows_), interop::to_row_count(frame_rows_),
            interop::scroll_view_top(scroll_snapshot_.history, scroll_snapshot_.pixels, scroll_snapshot_.row_height),
            frame_overlay_redraw_);
        if (scrollbar_visual_.visual_changed())
        {
            LOG2("scrollbar state visible=%d thumb_y=%.1f bar=%u visual=%d geom=%d",
                 scrollbar_visual_.visible() ? 1 : 0, scrollbar_visual_.thumb_y(), scrollbar_visual_.bar_width(),
                 scrollbar_visual_.visual_changed() ? 1 : 0, scrollbar_visual_.geometry_changed() ? 1 : 0);
        }
    }

    DWORD wait_timeout() const noexcept
    {
        return blink_timer_.wait_timeout(config_, frame_state_, content_painter_.has_blinking_text(),
                                         scroll_snapshot_.pixels, composition_.active());
    }

    template <typename Source>
    bool sync_provider(Source &provider)
    {
        return provider.provide(view_, composition_);
    }

    void prepare_frame_size()
    {
        const auto client_size = view_.client_size();
        if (client_size.width == 0 || client_size.height == 0)
        {
            win32::throw_last_error();
        }
        frame_size_ = client_size;
    }

    void reset_frame_damage()
    {
        scroll_only_frame_ = false;
        content_damage_.reset_frame();
        window_slide_full_ = false;
        frame_client_extent_changed_ = false;
    }

    void update_frame_dpi(bool &cursor_dirty)
    {
        frame_dpi_changed_ = frame_state_.dpi_changed(view_.dpi());
        if (!frame_dpi_changed_)
        {
            return;
        }
        text_.set_dpi(view_.dpi());
        glyphs_.reset();
        cursor_dirty = true;
    }

    void update_frame_metrics()
    {
        frame_metrics_ = text_.metrics();
        const auto text_row_height =
            interop::cell_line_height(frame_metrics_.ascent, frame_metrics_.descent, frame_metrics_.line_gap);
        const auto frame_row_height = scroll_snapshot_.row_height;
        assert(frame_row_height > 0.0);
        assert((text_row_height > frame_row_height ? text_row_height - frame_row_height
                                                   : frame_row_height - text_row_height) <= 0.001f);
        const auto metrics = console::terminal_metrics{
            .cell_width_px = static_cast<interop::window_dimension>(frame_metrics_.advance),
            .cell_height_px = static_cast<interop::window_dimension>(text_row_height),
        };
        if (metrics != terminal_metrics_)
        {
            terminal_metrics_ = metrics;
            provider_.provide_terminal_metrics(metrics);
        }
    }

    void update_frame_dimensions(bool force_full_redraw)
    {
        const auto view_columns = view_.width();
        const auto view_rows = view_.height();
        const bool dimensions_changed = force_full_redraw || view_columns != frame_columns_ || view_rows != frame_rows_;
        frame_resized_ = dimensions_changed;
        if (!dimensions_changed)
        {
            return;
        }
        LOG2("console resize old=%ux%u new=%ux%u", static_cast<unsigned>(frame_columns_),
             static_cast<unsigned>(frame_rows_), static_cast<unsigned>(view_columns), static_cast<unsigned>(view_rows));
        frame_columns_ = view_columns;
        frame_rows_ = view_rows;
    }

    void update_content_geometry()
    {
        const auto row_height = std::max(1.0, scroll_snapshot_.row_height);
        const bool scroll_window_changed = content_scroll_window_active_ != scroll_snapshot_.k_active;
        const bool content_geometry_changed = !content_painter_.configured() || frame_resized_ || frame_dpi_changed_ ||
                                              content_window_.visible_rows() != frame_rows_ ||
                                              content_window_.row_height() != row_height || scroll_window_changed;
        if (content_geometry_changed)
        {
            content_window_.update_on_layout(frame_rows_, static_cast<double>(frame_size_.width), row_height,
                                             scroll_snapshot_.k_active);
            content_scroll_window_active_ = scroll_snapshot_.k_active;
            content_rows_ = content_window_.window_rows();
            content_slide_chunk_ = content_window_.safe_slide_chunk(32);
            assert(content_slide_chunk_ > 0 && content_slide_chunk_ <= frame_rows_);
            row_cache_.reset(frame_columns_, content_rows_);
            const auto range_capacity = static_cast<interop::row_count>(content_rows_ / 2 + 1);
            content_damage_.reserve(range_capacity);
        }
        content_geometry_changed_ = content_geometry_changed;
    }

    void align_content_window_history()
    {
        if (view_.history_rebuilt_this_sync() || content_geometry_changed_)
        {
            content_window_.reset_slot_shift();
        }
        else if (const auto trimmed = view_.history_trimmed_this_sync(); trimmed != 0)
        {
            content_window_.note_history_trim(trimmed);
        }
    }

    void slide_content_window()
    {
        const auto history = view_.history_size();
        content_window_.set_total_rows(interop::scroll_total_rows(interop::to_history_row_count(history), frame_rows_));
        const auto view_top =
            interop::scroll_view_top(scroll_snapshot_.history, scroll_snapshot_.pixels, scroll_snapshot_.row_height);
        const auto old_window_top = content_window_.window_top();
        (void)content_window_.slide(view_top, content_slide_chunk_);
        window_slide_delta_ =
            static_cast<std::ptrdiff_t>(content_window_.window_top()) - static_cast<std::ptrdiff_t>(old_window_top);
        slide_old_top_ = old_window_top;
        content_rows_ = content_window_.window_rows();
    }

    void capture_frame_damage()
    {
        const auto history = view_.history_size();
        frame_changed_ = view_.dirty_full() || !view_.dirty_rows().empty() || view_.dirty_virtual_full() ||
                         !view_.dirty_virtual_rows().empty() || history != content_history_ ||
                         view_.history_changed_this_sync();
        frame_dirty_virtual_full_ = view_.dirty_virtual_full();
        frame_dirty_virtual_rows_.assign(view_.dirty_virtual_rows().begin(), view_.dirty_virtual_rows().end());
        view_.clear_damage();
        content_history_ = history;
    }

    void include_window_slide_damage()
    {
        const auto slide_amount = static_cast<interop::virtual_row_count>(
            window_slide_delta_ < 0 ? -window_slide_delta_ : window_slide_delta_);
        const bool incremental_slide = window_slide_delta_ != 0 && content_painter_.visible() &&
                                       !content_geometry_changed_ && !frame_resized_ && !frame_dpi_changed_ &&
                                       slide_amount <= content_slide_chunk_;
        if (window_slide_delta_ != 0 && !incremental_slide)
        {
            window_slide_full_ = true;
        }
        content_damage_.include_window_damage(content_window_, frame_dirty_virtual_rows_, frame_dirty_virtual_full_,
                                              window_slide_delta_, slide_old_top_, incremental_slide);
    }

    bool try_scroll_only_frame(bool cursor_dirty, bool force_full_redraw)
    {
        if (force_full_redraw || cursor_dirty || frame_changed_ || content_geometry_changed_ || frame_overlay_redraw_ ||
            window_slide_full_ || frame_resized_ || frame_dpi_changed_ || content_damage_.full() ||
            content_damage_.partial() || !content_painter_.configured() || !content_painter_.visible() ||
            !frame_scroll_changed_ || scroll_snapshot_.pixels <= 0.0 || cursor_state_.visible() ||
            scrollbar_visual_.animation_active() || view_.scrollbar_hovered() != scrollbar_visual_.hovered() ||
            content_painter_.has_blinking_text() || frame_client_extent_changed_)
        {
            return false;
        }
        update_scrollbar_state();
        assert(!scrollbar_visual_.geometry_changed());
        content_damage_.clear_full_after_present();
        scroll_only_frame_ = true;
        return true;
    }

    void sample_input_state()
    {
        frame_cursor_position_ = view_.cursor_position();
        frame_cursor_appearance_ = view_.cursor_appearance();
        frame_selection_ = view_.selection();
        frame_composition_changed_ = composition_.changed();
        frame_focused_ = view_.has_focus();
    }

    void update_change_flags(bool cursor_dirty)
    {
        frame_cursor_changed_ =
            cursor_dirty || frame_state_.cursor_changed(frame_cursor_position_, frame_cursor_appearance_);
        frame_selection_changed_ = frame_state_.selection_changed(frame_selection_);
        frame_focus_changed_ = frame_state_.focus_changed(frame_focused_);
        blink_timer_.update_on_frame(config_, frame_cursor_changed_, frame_focus_changed_, frame_focused_,
                                     frame_blink_on_, frame_text_blink_on_);
        frame_blink_changed_ = frame_state_.blink_changed(frame_blink_on_);
        frame_text_blink_changed_ =
            frame_state_.text_blink_changed(content_painter_.has_blinking_text(), frame_text_blink_on_);
    }

    void include_forced_full_damage(bool force_full_redraw)
    {
        LOG2("content full flags resize=%d dpi=%d geom=%d slide=%d vfull=%d focus=%d blink=%d force=%d",
             frame_resized_ ? 1 : 0, frame_dpi_changed_ ? 1 : 0, content_geometry_changed_ ? 1 : 0,
             window_slide_full_ ? 1 : 0, frame_dirty_virtual_full_ ? 1 : 0, frame_focus_changed_ ? 1 : 0,
             frame_text_blink_changed_ ? 1 : 0, force_full_redraw ? 1 : 0);
        if (frame_resized_ || frame_dpi_changed_ || content_geometry_changed_ || window_slide_full_ ||
            frame_dirty_virtual_full_ || frame_focus_changed_ || frame_text_blink_changed_ || force_full_redraw)
        {
            content_damage_.include_full();
        }
    }

    void update_content_surface()
    {
        update_scrollbar_state();
        const auto bar_width = scrollbar_visual_.bar_width();
        // Quantize the content surface width to the current column bucket.
        // Sub-cell client width changes then only update the client extent and
        // composition clip instead of rebuilding and repainting the surface.
        const auto content_width = content_surface_width_for_columns(frame_columns_, frame_metrics_.advance,
                                                                     static_cast<interop::render>(bar_width));
        assert(content_width >= frame_size_.width);
        const auto content_extent = interop::window_extent{
            content_width, static_cast<interop::window_dimension>(content_window_.surface_height_px())};
        bool surface_changed{};
        bool client_changed{};
        if (const auto result = content_painter_.update_on_surface(presenter_, frame_size_, content_extent, bar_width,
                                                                   surface_changed, client_changed);
            result != d3d12ui::device_result::success)
        {
            LOG2("content surface configure failed result=%u", static_cast<unsigned>(result));
            thread_host_.request_stop();
            return;
        }
        if (surface_changed)
        {
            overlay_painter_.invalidate_gpu_surface();
            content_damage_.include_full();
        }
        if (client_changed)
        {
            frame_client_extent_changed_ = true;
        }
    }

    void sample_frame(bool cursor_dirty, bool force_full_redraw)
    {
        prepare_frame_size();
        reset_frame_damage();
        update_frame_dpi(cursor_dirty);
        update_frame_metrics();
        update_frame_dimensions(force_full_redraw);
        update_content_geometry();
        align_content_window_history();
        slide_content_window();
        capture_frame_damage();
        include_window_slide_damage();
        if (try_scroll_only_frame(cursor_dirty, force_full_redraw))
        {
            return;
        }
        sample_input_state();
        update_change_flags(cursor_dirty);
        include_forced_full_damage(force_full_redraw);
        update_content_surface();
    }

    void record_frame_state()
    {
        const auto old_cursor_position = frame_state_.cursor_position();
        frame_state_.record(frame_cursor_position_, frame_cursor_appearance_, frame_selection_, frame_focused_,
                            frame_blink_on_, frame_text_blink_on_, view_.dpi());
        composition_.commit();
        if (frame_cursor_changed_ &&
            (old_cursor_position.x != frame_cursor_position_.x || old_cursor_position.y != frame_cursor_position_.y))
        {
            LOG2("cursor moved from (%d,%d) to (%d,%d)", old_cursor_position.x, old_cursor_position.y,
                 frame_cursor_position_.x, frame_cursor_position_.y);
        }
    }

    [[nodiscard]] bool should_present() const noexcept
    {
        return frame_changed_ || frame_resized_ || frame_scroll_changed_ || frame_scroll_window_changed_ ||
               frame_cursor_changed_ || frame_selection_changed_ || scrollbar_visual_.visual_changed() ||
               frame_focus_changed_ || frame_composition_changed_ || frame_blink_changed_ ||
               frame_text_blink_changed_ || frame_dpi_changed_ || frame_client_extent_changed_;
    }

    [[nodiscard]] bool can_present_scrollbar_only() const noexcept
    {
        return content_painter_.visible() && scrollbar_visual_.visual_changed() && !content_damage_.full() &&
               !content_damage_.partial();
    }

    void present_overlay_and_finish(bool content_geometry_changed)
    {
        const auto overlay_result = present_overlay_state(content_geometry_changed);
        if (overlay_result != d3d12ui::device_result::success)
        {
            finish_present(overlay_result);
            return;
        }
        finish_present(d3d12ui::device_result::success);
    }

    void update_content_frame(bool &paint_full, bool &paint_partial)
    {
        content_painter_.update_on_frame(view_, frame_state_, composition_, content_window_, content_damage_,
                                         row_cache_, grid_painter_, glyphs_, config_, scheme_, presenter_,
                                         frame_metrics_, paint_full, paint_partial);
    }

    void clear_presented_damage(bool paint_full)
    {
        if (paint_full)
        {
            content_geometry_changed_ = false;
            content_damage_.clear_full_after_present();
            return;
        }
        content_damage_.clear_partial_after_present();
    }

    d3d12ui::device_result present_content_frame(bool paint_full, bool paint_partial)
    {
        cursor_state_.build_quads(frame_state_, content_window_, frame_columns_, row_cache_, glyphs_, config_, scheme_,
                                  frame_metrics_);
        if (paint_partial)
        {
            content_damage_.build_row_bands(content_window_, content_painter_.configured_extent().width);
            // The ring layout and the content swapchain must not be displayed
            // with opposite generations. Commit the new mapping while the old
            // swapchain still holds every retained visible row; new rows live
            // outside the viewport because the chunk is bounded by the guard.
            presenter_.update_composition(composition_content_view(), scrollbar_visual_.thumb_y(),
                                          scrollbar_visual_.visible());
        }
        const auto geometry_changed = paint_full ? content_geometry_changed_ : false;
        const auto result = content_painter_.present_on_frame(presenter_, glyphs_, cursor_state_, content_damage_,
                                                              paint_full, paint_partial);
        if (result != d3d12ui::device_result::success)
        {
            return finish_present(result);
        }
        clear_presented_damage(paint_full);
        present_overlay_and_finish(geometry_changed);
        return d3d12ui::device_result::success;
    }

    d3d12ui::device_result present_frame()
    {
        if (!content_painter_.configured())
        {
            return d3d12ui::device_result::failed;
        }
        if (can_present_scrollbar_only())
        {
            present_overlay_and_finish(false);
            return d3d12ui::device_result::success;
        }
        bool paint_full{};
        bool paint_partial{};
        update_content_frame(paint_full, paint_partial);
        if (!paint_full && !paint_partial)
        {
            present_overlay_and_finish(false);
            return d3d12ui::device_result::success;
        }
        return present_content_frame(paint_full, paint_partial);
    }

    void log_scrollbar_present_interval()
    {
#if COREHOST_LOG_LEVEL >= 2 && !defined(COREHOST_DISABLE_LOG)
        if (!scrollbar_visual_.visual_changed())
        {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (last_scrollbar_present_ != std::chrono::steady_clock::time_point{})
        {
            const auto elapsed = std::chrono::duration<float, std::milli>(now - last_scrollbar_present_).count();
            LOG2("scrollbar frame interval ms=%.2f", elapsed);
        }
        last_scrollbar_present_ = now;
#endif
    }

    d3d12ui::device_result finish_present(d3d12ui::device_result result)
    {
        if (result != d3d12ui::device_result::success)
        {
            return result;
        }
        log_scrollbar_present_interval();
        LOG2("render done");
        if (!initial_frame_reported_)
        {
            initial_frame_reported_ = true;
            thread_host_.notify_grid();
        }
        return d3d12ui::device_result::success;
    }

    void stop_for_failure()
    {
        thread_host_.request_stop();
        thread_host_.stop_event().set();
        provider_.report_renderer_failure();
    }

    bool initialize_renderer(UINT dpi, interop::window_extent client_extent)
    {
        LOG2("render thread start");
        if (presenter_.initialize(window_, dpi, client_extent, text_, palette(), transparent_, config_) !=
            d3d12ui::device_result::success)
        {
            LOG2("renderer initialization failed; reporting failure");
            stop_for_failure();
            return false;
        }
        LOG2("render initialized");
        LOG2("render first frame");
        return true;
    }

    void shutdown_renderer(bool device_lost)
    {
        if (device_lost || !presenter_.initialized())
        {
            presenter_.reset();
            return;
        }
        const auto shutdown_result = presenter_.shutdown();
        if (shutdown_result != d3d12ui::device_result::success)
        {
            LOG2("renderer shutdown wait failed result=%u", static_cast<unsigned>(shutdown_result));
        }
    }

    void release_gpu_resources() noexcept
    {
        LOG2("renderer gpu release begin");
        assert(presenter_.initialized());
        const auto shutdown_result = presenter_.shutdown();
        if (shutdown_result != d3d12ui::device_result::success)
        {
            LOG2("renderer gpu release wait failed result=%u", static_cast<unsigned>(shutdown_result));
        }
        LOG2("renderer gpu released");
    }

    bool restore_gpu_resources(bool &cursor_dirty, bool &first_frame, bool &force_pull)
    {
        LOG2("renderer gpu restore begin dpi=%u client=%zux%zu", static_cast<unsigned>(view_.dpi()),
             static_cast<std::size_t>(view_.client_size().width), static_cast<std::size_t>(view_.client_size().height));
        if (!initialize_renderer(view_.dpi(), view_.client_size()))
        {
            return false;
        }
        glyphs_.invalidate_gpu_backing();
        content_painter_.invalidate_gpu_surface();
        overlay_painter_.invalidate_gpu_surface();
        blink_timer_.clear();
        content_damage_.include_full();
        cursor_dirty = true;
        first_frame = true;
        force_pull = true;
        LOG2("renderer gpu restored");
        return true;
    }

    void update_scroll_snapshot()
    {
        const auto next_scroll = provider_.provide_scroll_snapshot();
        const auto &previous_scroll = scroll_snapshot_;
        frame_scroll_changed_ = next_scroll.pixels != previous_scroll.pixels ||
                                next_scroll.history != previous_scroll.history ||
                                next_scroll.row_height != previous_scroll.row_height;
        const bool k_changed = next_scroll.k_active != previous_scroll.k_active;
        bool window_changed = k_changed || next_scroll.history != previous_scroll.history ||
                              next_scroll.row_height != previous_scroll.row_height;
        if (frame_rows_ != 0)
        {
            if (next_scroll.k_active)
            {
                window_changed = window_changed || next_scroll.history_lock_top != previous_scroll.history_lock_top;
            }
            else
            {
                const auto next_visible =
                    interop::scroll_visible_window(next_scroll.history_lock_top, next_scroll.history, frame_rows_);
                const auto previous_visible = interop::scroll_visible_window(previous_scroll.history_lock_top,
                                                                             previous_scroll.history, frame_rows_);
                window_changed = window_changed || next_visible.top != previous_visible.top ||
                                 next_visible.rows != previous_visible.rows;
            }
        }
        frame_scroll_window_changed_ = window_changed;
        frame_overlay_redraw_ = next_scroll.arrow_pressed != previous_scroll.arrow_pressed;
        scroll_snapshot_ = next_scroll;
    }

    void update_color_scheme(bool &force_full_redraw)
    {
        const auto next_dark = provider_.provide_dark();
        if (next_dark == dark_)
        {
            return;
        }
        dark_ = next_dark;
        scheme_ = select_color_scheme(config_, dark_);
        presenter_.set_palette(scheme_.palette, transparent_);
        colors_valid_ = false;
        force_full_redraw = true;
        LOG2("renderer color scheme dark=%d", dark_ ? 1 : 0);
    }

    void update_terminal_colors(bool &force_full_redraw)
    {
        const auto &next = view_.terminal_colors();
        if (colors_valid_ && next == colors_)
        {
            return;
        }
        colors_ = next;
        colors_valid_ = true;

        auto &palette = scheme_.palette;
        for (std::size_t index = 0; index < palette.indexed.size(); ++index)
        {
            palette.indexed[index] = console::console_color_from_rgb(next.indexed[index]);
        }
        palette.default_foreground = console::console_color_from_rgb(next.foreground);
        palette.default_background = console::console_color_from_rgb(next.background);
        scheme_.foreground = palette.default_foreground;
        scheme_.background = palette.default_background;
        scheme_.cursor = console::console_color_from_rgb(next.cursor);
        presenter_.set_palette(palette, transparent_);
        force_full_redraw = true;
        LOG2("renderer terminal colors changed");
    }

    void update_transparency(bool &force_full_redraw)
    {
        const auto next_transparent = provider_.provide_transparent();
        if (next_transparent == transparent_)
        {
            return;
        }
        transparent_ = next_transparent;
        presenter_.set_transparent(transparent_, scheme_.palette);
        force_full_redraw = true;
        LOG2("renderer transparent background=%d", transparent_ ? 1 : 0);
    }

    void update_visual_state(bool &force_full_redraw)
    {
        update_color_scheme(force_full_redraw);
        update_transparency(force_full_redraw);
    }

    void sync_provider_if_needed(bool damage_pending, bool &force_pull, bool &cursor_dirty)
    {
        bool pulled{};
        if (damage_pending || force_pull || frame_scroll_window_changed_)
        {
            pulled = sync_provider(provider_);
        }
        force_pull = false;
        if (pulled)
        {
            cursor_dirty = true;
        }
    }

    bool present_scroll_only_frame()
    {
        if (!scroll_only_frame_)
        {
            return false;
        }
        scroll_only_frame_ = false;
        present_overlay_and_finish(false);
        return true;
    }

    void include_cursor_damage()
    {
        bool damage_full{};
        bool old_row_valid{};
        bool new_row_valid{};
        bool composition_old_valid{};
        bool composition_new_valid{};
        interop::row_count old_row{};
        interop::row_count new_row{};
        interop::row_count composition_old_row{};
        interop::row_count composition_new_row{};
        cursor_state_.update_on_frame(
            view_, frame_state_, scroll_snapshot_.pixels, content_window_, frame_cursor_changed_, frame_blink_changed_,
            frame_composition_changed_, composition_.active(), damage_full, old_row_valid, old_row, new_row_valid,
            new_row, composition_old_valid, composition_old_row, composition_new_valid, composition_new_row);
        content_damage_.include_cursor_rows(damage_full, old_row_valid, old_row, new_row_valid, new_row,
                                            composition_old_valid, composition_old_row, composition_new_valid,
                                            composition_new_row, content_rows_);
    }

    void update_frame_damage()
    {
        selection_state_.update_on_frame(frame_state_, content_window_, frame_selection_changed_);
        include_cursor_damage();
        content_damage_.include_rows(selection_state_.dirty_rows(), content_rows_);
        if (content_damage_.partial())
        {
            content_damage_.include_rows(grid_painter_.transient_rows(), content_rows_);
        }
    }

    [[nodiscard]] bool has_presentable_surface() const noexcept
    {
        return content_damage_.full() || content_damage_.partial() || frame_scroll_changed_ ||
               frame_scroll_window_changed_ || scrollbar_visual_.visual_changed() || frame_client_extent_changed_;
    }

    [[nodiscard]] bool needs_overlay_only_present() const noexcept
    {
        return content_painter_.configured() && content_painter_.visible() && frame_scroll_changed_ &&
               !content_damage_.full() && !content_damage_.partial() && !scrollbar_visual_.visual_changed();
    }

    bool present_overlay_only_if_needed()
    {
        if (!needs_overlay_only_present())
        {
            return false;
        }
        present_overlay_and_finish(false);
        return true;
    }

    d3d12ui::device_result present_frame_with_log()
    {
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto frame_start = std::chrono::steady_clock::now();
#endif
        const auto present_result = present_frame();
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto frame_ms =
            std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - frame_start).count();
        LOG2("present_frame total=%.3f scrollbar=%d", frame_ms, scrollbar_visual_.visual_changed() ? 1 : 0);
#endif
        return present_result;
    }

    renderer_presenter::recovery_result recover_from_device_loss()
    {
        const auto result = presenter_.recover_device(window_, view_.dpi(), view_.client_size(), text_, glyphs_,
                                                      palette(), transparent_, config_, thread_host_.stop_event(),
                                                      thread_host_.wake_event(), window_minimized_);
        if (result == renderer_presenter::recovery_result::success)
        {
            return result;
        }
        if (result == renderer_presenter::recovery_result::suspended)
        {
            LOG2("device lost recovery suspended for minimize");
            return result;
        }
        LOG2("device lost recovery exhausted; reporting failure");
        stop_for_failure();
        return result;
    }

    void reset_after_device_loss(bool &cursor_dirty, bool &first_frame, bool &force_pull)
    {
        cursor_dirty = true;
        first_frame = true;
        force_pull = true;
        content_painter_.clear();
        overlay_painter_.invalidate_gpu_surface();
        content_damage_.include_full();
    }

    bool handle_present_result(d3d12ui::device_result result, bool &device_lost, bool &cursor_dirty, bool &first_frame,
                               bool &force_pull)
    {
        if (result == d3d12ui::device_result::success)
        {
            return true;
        }
        if (result != d3d12ui::device_result::device_lost)
        {
            LOG2("present failed result=%u; reporting failure", static_cast<unsigned>(result));
            stop_for_failure();
            return false;
        }
        LOG2("device lost detected");
        device_lost = true;
        const auto recovery = recover_from_device_loss();
        if (recovery == renderer_presenter::recovery_result::suspended)
        {
            device_lost = false;
            return true;
        }
        if (recovery != renderer_presenter::recovery_result::success)
        {
            return false;
        }
        device_lost = false;
        reset_after_device_loss(cursor_dirty, first_frame, force_pull);
        return true;
    }

    bool wait_for_frame(bool &force_full_redraw, bool &first_frame, bool &damage_pending)
    {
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
        bool clock_driven{};
        return !thread_host_.wait_for_next_frame(timeout, scrollbar_visual_.animation_active(), damage_event_,
                                                 clock_driven, damage_pending);
    }

    void update_provider_frame_inputs(bool damage_pending, bool &force_pull, bool &cursor_dirty,
                                      bool &force_full_redraw)
    {
        update_scroll_snapshot();
        update_visual_state(force_full_redraw);
        sync_provider_if_needed(damage_pending, force_pull, cursor_dirty);
        update_terminal_colors(force_full_redraw);
        sample_frame(cursor_dirty, force_full_redraw);
        force_full_redraw = false;
    }

    bool present_sampled_frame(bool &cursor_dirty, bool &first_frame, bool &force_pull, bool &device_lost)
    {
        if (present_scroll_only_frame())
        {
            return true;
        }
        record_frame_state();
        update_frame_damage();
        cursor_dirty = false;
        if (!should_present() || !has_presentable_surface())
        {
            return true;
        }
        if (present_overlay_only_if_needed())
        {
            return true;
        }
        const auto result = present_frame_with_log();
        return handle_present_result(result, device_lost, cursor_dirty, first_frame, force_pull);
    }

    bool render_frame(bool &cursor_dirty, bool &first_frame, bool &force_full_redraw, bool &force_pull,
                      bool &device_lost)
    {
        bool damage_pending{};
        if (!wait_for_frame(force_full_redraw, first_frame, damage_pending))
        {
            return false;
        }
        if (window_minimized_.load(std::memory_order_acquire))
        {
            return true;
        }
        update_provider_frame_inputs(damage_pending, force_pull, cursor_dirty, force_full_redraw);
        return present_sampled_frame(cursor_dirty, first_frame, force_pull, device_lost);
    }

    void run()
    {
        if (!initialize_renderer(initial_dpi_, initial_client_extent_))
        {
            return;
        }
        bool cursor_dirty = true;
        bool first_frame = true;
        bool force_full_redraw = false;
        bool device_lost = false;
        bool force_pull = true;
        for (;;)
        {
            if (!window_minimized_.load(std::memory_order_acquire))
            {
                if (presenter_.initialized())
                {
                    if (!render_frame(cursor_dirty, first_frame, force_full_redraw, force_pull, device_lost))
                    {
                        break;
                    }
                    continue;
                }
                (void)sync_provider(provider_);
                const auto client = view_.client_size();
                if (client.width != 0 && client.height != 0)
                {
                    if (!restore_gpu_resources(cursor_dirty, first_frame, force_pull))
                    {
                        break;
                    }
                    continue;
                }
            }
            else if (presenter_.initialized())
            {
                release_gpu_resources();
            }
            LOG2("renderer gpu waiting for restore");
            if (thread_host_.wait_for_gpu_restore_or_stop())
            {
                break;
            }
        }
        shutdown_renderer(device_lost);
    }

    [[nodiscard]] const config::console_palette &palette() const noexcept
    {
        return scheme_.palette;
    }

    // Immutable inputs and window lifetime.
    const config::corehost_config &config_;
    config::color_scheme scheme_;

    // UI-owned render state pulled through the provider.
    bool dark_{true};
    corehost::console::terminal_colors colors_{};
    bool colors_valid_{};
    corehost::console::terminal_metrics terminal_metrics_{};
    bool transparent_{};
    Provider &provider_;
    HWND window_{};
    UINT initial_dpi_{};
    interop::window_extent initial_client_extent_{};
    win32::event_view damage_event_{};
    std::atomic_bool window_minimized_{};

    // Rendering resources.
    renderer_presenter presenter_;
    uitext::text_engine text_;
    uitext::cell_metrics initial_metrics_{};
    renderer_glyph_cache glyphs_{text_};
    renderer_thread_host thread_host_;
    window_scroll_snapshot scroll_snapshot_;

    // Retained renderer snapshot and per-row render state.
    renderer_view view_;
    renderer_composition_state composition_;
    renderer_frame_state frame_state_;
    renderer_blink_timer blink_timer_;
    renderer_scrollbar_state scrollbar_visual_;
    renderer_content_window content_window_;
    renderer_content_damage content_damage_;
    renderer_content_painter content_painter_;
    renderer_cursor_state cursor_state_;
    renderer_selection_state selection_state_;
    renderer_overlay_painter overlay_painter_;
    renderer_row_cache row_cache_;
    renderer_grid_painter grid_painter_;

    // Current frame geometry and sampled input.
    interop::window_extent frame_size_{};
    uitext::cell_metrics frame_metrics_{};
    interop::column_count frame_columns_{};
    interop::row_count frame_rows_{};
    interop::row_count content_rows_{};
    interop::virtual_row_index slide_old_top_{};
    std::ptrdiff_t window_slide_delta_{};
    interop::row_count content_slide_chunk_{};
    bool content_geometry_changed_{};
    bool content_scroll_window_active_{};
    std::vector<interop::virtual_row_index> frame_dirty_virtual_rows_;
    bool frame_dirty_virtual_full_{};
    bool window_slide_full_{};
    bool scroll_only_frame_{};
    interop::history_row_count content_history_{};
    screen::coord frame_cursor_position_{};
    corehost::console::cursor_state frame_cursor_appearance_{};
    corehost::console::selection_range frame_selection_{};
    bool frame_focused_{};

    // Current frame change flags.
    bool frame_changed_{};
    bool frame_dpi_changed_{};
    bool frame_resized_{};
    bool frame_client_extent_changed_{};
    bool frame_scroll_changed_{};
    bool frame_scroll_window_changed_{};
    bool frame_cursor_changed_{};
    bool frame_selection_changed_{};
    bool frame_focus_changed_{};
    bool frame_composition_changed_{};
    bool frame_overlay_redraw_{};
    bool frame_blink_on_{};
    bool frame_text_blink_on_{};
    bool frame_blink_changed_{};
    bool frame_text_blink_changed_{};

#if COREHOST_LOG_LEVEL >= 2 && !defined(COREHOST_DISABLE_LOG)
    std::chrono::steady_clock::time_point last_scrollbar_present_{};
#endif

    // Locking and wakeup state.
    bool initial_frame_reported_{};
};

} // namespace corehost::window

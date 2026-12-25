#pragma once

#include "libconfig/config.hpp"
#include "libconsole/console_context.hpp"
#include "cell_grid_layout.hpp"
#include "libinterop/cell_geometry.hpp"
#include "libinterop/window_geometry_calculations.hpp"
#include "libscreen/whitespace.hpp"
#include "selection_auto_scroll.hpp"
#include "utility/log.hpp"

#include <Windows.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

namespace corehost::window
{
// Owns the window's quick-edit selection state machine. Callers hold the
// console lock while invoking the interaction methods; layout and presented
// scroll are passed in by the caller, and the selection module stores no
// context, scroll, config, client-size, DPI or window references.
class window_selection final
{
  public:
    window_selection() = default;

    template <typename ScrollTarget>
    void on_mouse(corehost::console::console_context &context, ScrollTarget &scroll, const cell_grid_layout &layout,
                  interop::scroll_render presented_pixels, interop::history_row_count presented_history,
                  const config::corehost_config &config, interop::dip_extent client_size, HWND window, interop::dip x,
                  interop::dip y, bool button_down, bool moved)
    {
        selection_mouse_x_ = x;
        selection_mouse_y_ = y;
        if (client_size.width <= 0.0f || client_size.height <= 0.0f)
        {
            stop_auto_scroll(window);
            return;
        }
        synchronize_history_layout(context);

        const auto columns = context.screen().width();
        const auto rows = context.screen().height();
        assert(columns != 0 && rows != 0);
        const auto cell = layout.cell_at(std::max(0.0f, x), std::max(0.0f, y));
        const auto cell_x =
            static_cast<std::int32_t>(std::min<std::size_t>(static_cast<std::size_t>(columns) - 1, cell.x));
        const auto cell_y =
            static_cast<std::int32_t>(std::min<std::size_t>(static_cast<std::size_t>(rows) - 1, cell.y));

        const auto cell_height = std::max(1.0f, layout.cell_height());
        const auto view_top = interop::scroll_view_top(presented_history, presented_pixels, cell_height);
        const auto total_rows = interop::scroll_total_rows(presented_history, rows);
        const auto max_virtual_y = static_cast<double>(total_rows) - 1;
        const auto virtual_y = static_cast<std::size_t>(std::clamp(
            std::floor(view_top + static_cast<double>(std::max(0.0f, y)) / cell_height), 0.0, max_virtual_y));

        if (button_down && !moved && !selecting_)
        {
            const auto now = ::GetTickCount64();
            const bool same = cell_x == last_click_x_ && cell_y == last_click_y_ &&
                              now - last_click_time_ <= static_cast<std::uint64_t>(::GetDoubleClickTime());
            click_count_ = same ? click_count_ + 1 : 1;
            last_click_time_ = now;
            last_click_x_ = interop::to_column_count(static_cast<std::size_t>(cell_x));
            last_click_y_ = interop::to_row_count(static_cast<std::size_t>(cell_y));

            if (click_count_ == 2 && config.mouse.selection_double_click)
            {
                select_word(context, static_cast<std::size_t>(cell_x), virtual_y);
                return;
            }
            if (click_count_ >= 3)
            {
                if (config.mouse.selection_triple_click)
                {
                    virtual_selection_ = {.active = true,
                                          .mode = corehost::console::selection_mode::line,
                                          .anchor_x = 0,
                                          .anchor_y = interop::to_virtual_row_index(virtual_y),
                                          .caret_x = interop::to_column_count(columns - 1),
                                          .caret_y = interop::to_virtual_row_index(virtual_y)};
                    sync_to_kernel(context);
                    click_count_ = 0;
                    return;
                }
                click_count_ = 1;
            }

            virtual_selection_ = {.active = false,
                                  .mode = corehost::console::selection_mode::text,
                                  .anchor_x = interop::to_column_count(static_cast<std::size_t>(cell_x)),
                                  .anchor_y = interop::to_virtual_row_index(virtual_y),
                                  .caret_x = interop::to_column_count(static_cast<std::size_t>(cell_x)),
                                  .caret_y = interop::to_virtual_row_index(virtual_y)};
            selection_anchor_x_ = x;
            selection_anchor_y_ = y;
            selecting_ = true;
            sync_to_kernel(context);
        }
        if (!button_down)
        {
            selecting_ = false;
        }
        if (selecting_ && moved)
        {
            const auto cell_width = std::max(1, static_cast<int>(std::ceil(layout.cell_width())));
            const auto threshold = static_cast<float>((cell_width + 1) / 2);
            const auto dx = x - selection_anchor_x_;
            const auto dy = y - selection_anchor_y_;
            const auto distance_squared = dx * dx + dy * dy;
            virtual_selection_.active = distance_squared >= threshold * threshold;
            virtual_selection_.mode = corehost::console::selection_mode::text;
            if (distance_squared < static_cast<float>(cell_width) * static_cast<float>(cell_width))
            {
                virtual_selection_.caret_x = virtual_selection_.anchor_x;
                virtual_selection_.caret_y = virtual_selection_.anchor_y;
            }
            else
            {
                virtual_selection_.caret_x = interop::to_column_count(static_cast<std::size_t>(cell_x));
                virtual_selection_.caret_y = interop::to_virtual_row_index(virtual_y);
            }
            sync_to_kernel(context);
        }
        update_auto_scroll_state(context, scroll, config, client_size, layout.cell_height(), window);
    }

    template <typename ScrollTarget>
    void on_auto_scroll_timer(corehost::console::console_context &context, ScrollTarget &scroll,
                              const cell_grid_layout &layout, interop::scroll_render presented_pixels,
                              interop::history_row_count presented_history, const config::corehost_config &config,
                              interop::dip_extent client_size, HWND window)
    {
        if (auto_scroll_timer_ == 0)
        {
            return;
        }
        const auto previous_direction = auto_scroll_direction_;
        on_mouse(context, scroll, layout, presented_pixels, presented_history, config, client_size, window,
                 selection_mouse_x_, selection_mouse_y_, true, true);
        if (auto_scroll_timer_ == 0 || auto_scroll_direction_ == selection_auto_scroll_direction::none)
        {
            return;
        }
        // A direction change already scrolled immediately inside on_mouse();
        // an unchanged direction needs this timer's one-row request.
        if (auto_scroll_direction_ == previous_direction)
        {
            request_auto_scroll(scroll, auto_scroll_direction_);
        }
    }

    void sync_alternate_screen(corehost::console::console_context &context, HWND window) noexcept
    {
        const auto alternate = context.screen().alternate_active();
        if (alternate == alternate_active_)
        {
            return;
        }
        alternate_active_ = alternate;
        stop_auto_scroll(window);
    }

    void clear(corehost::console::console_context &context, HWND window) noexcept
    {
        invalidate(context);
        selection_history_generation_ = context.screen().history_layout_generation();
        stop_auto_scroll(window);
    }

    [[nodiscard]] bool has_selection(corehost::console::console_context &context) noexcept
    {
        synchronize_history_layout(context);
        // A selection can live only in virtual coordinates when it includes
        // scrollback; the console state can only represent visible rows.
        return virtual_selection_.active || context.state().selection().active;
    }

    [[nodiscard]] bool auto_scroll_active() const noexcept
    {
        return auto_scroll_timer_ != 0 && auto_scroll_direction_ != selection_auto_scroll_direction::none;
    }

    // History layout changes invalidate virtual selection coordinates. The
    // owner calls this under the console lock before selection/UIA reads and
    // when console history may have reflowed. Do not KillTimer here: this may
    // run from a UIA callback or the console reader thread.
    void synchronize_history_layout(corehost::console::console_context &context) noexcept
    {
        const auto generation = context.screen().history_layout_generation();
        if (generation == selection_history_generation_)
        {
            return;
        }
        selection_history_generation_ = generation;
        if (virtual_selection_.active || context.state().selection().active)
        {
            invalidate(context);
        }
    }

    void text_into(corehost::console::console_context &context, std::u16string &text)
    {
        synchronize_history_layout(context);
        text.clear();
        if (virtual_selection_.active)
        {
            corehost::console::selection_text_into(context.screen(), virtual_selection_, text);
        }
        else if (context.state().selection().active)
        {
            context.state().selected_text_into(context.screen(), text);
        }
        LOG2("copy shortcut text length=%zu", text.size());
    }

    [[nodiscard]] const corehost::console::selection_range *renderer_override() const noexcept
    {
        return virtual_selection_.active ? &virtual_selection_ : nullptr;
    }

    // UIA selection uses virtual (history + visible) rows. UIA callbacks run on
    // the window/UI thread, so this must not call KillTimer; a pending timer
    // stops on its next window-thread tick after selecting_ is cleared.
    void select_virtual_range(corehost::console::console_context &context, std::size_t anchor_x, std::size_t anchor_y,
                              std::size_t caret_x, std::size_t caret_y, corehost::console::selection_mode mode) noexcept
    {
        synchronize_history_layout(context);
        const auto columns = static_cast<std::size_t>(context.screen().width());
        const auto rows = static_cast<std::size_t>(context.screen().height());
        assert(columns != 0 && rows != 0);
        const auto history = context.screen().history_size();
        if (columns == 0 || rows == 0)
        {
            invalidate(context);
            return;
        }
        const auto max_x = columns - 1;
        const auto max_y = static_cast<std::size_t>(interop::scroll_total_rows(interop::to_history_row_count(history),
                                                                               interop::to_row_count(rows))) -
                           1;
        virtual_selection_ = {.active = true,
                              .mode = mode,
                              .anchor_x = interop::to_column_count(std::min(anchor_x, max_x)),
                              .anchor_y = interop::to_virtual_row_index(std::min(anchor_y, max_y)),
                              .caret_x = interop::to_column_count(std::min(caret_x, max_x)),
                              .caret_y = interop::to_virtual_row_index(std::min(caret_y, max_y))};
        selecting_ = false;
        click_count_ = 0;
        auto_scroll_direction_ = selection_auto_scroll_direction::none;
        sync_to_kernel(context);
    }

  private:
    [[nodiscard]] selection_auto_scroll_direction auto_scroll_direction(
        const corehost::console::console_context &context, const config::corehost_config &config,
        interop::dip_extent client_size, float cell_height) const noexcept
    {
        if (!selecting_ || !virtual_selection_.active || context.screen().alternate_active() ||
            config.mouse.selection_auto_scroll_interval_ms == 0 || config.mouse.selection_auto_scroll_edge_rows == 0)
        {
            return selection_auto_scroll_direction::none;
        }
        return selection_auto_scroll_at(selection_mouse_y_, client_size.height, cell_height,
                                        config.mouse.selection_auto_scroll_edge_rows);
    }

    template <typename ScrollTarget>
    void update_auto_scroll_state(corehost::console::console_context &context, ScrollTarget &scroll,
                                  const config::corehost_config &config, interop::dip_extent client_size,
                                  float cell_height, HWND window)
    {
        const auto direction = auto_scroll_direction(context, config, client_size, cell_height);
        if (direction == selection_auto_scroll_direction::none)
        {
            stop_auto_scroll(window);
            return;
        }
        const bool direction_changed = direction != auto_scroll_direction_;
        auto_scroll_direction_ = direction;
        if (auto_scroll_timer_ == 0)
        {
            assert(window != nullptr);
            auto_scroll_timer_ = ::SetTimer(window, selection_auto_scroll_timer_id,
                                            config.mouse.selection_auto_scroll_interval_ms, nullptr);
            if (auto_scroll_timer_ == 0)
            {
                auto_scroll_direction_ = selection_auto_scroll_direction::none;
                return;
            }
        }
        if (direction_changed)
        {
            request_auto_scroll(scroll, direction);
        }
    }

    template <typename ScrollTarget>
    static void request_auto_scroll(ScrollTarget &scroll, selection_auto_scroll_direction direction) noexcept
    {
        if (direction == selection_auto_scroll_direction::up)
        {
            scroll.scroll_by_rows(1.0);
        }
        else if (direction == selection_auto_scroll_direction::down)
        {
            scroll.scroll_by_rows(-1.0);
        }
    }

    void stop_auto_scroll(HWND window) noexcept
    {
        auto_scroll_direction_ = selection_auto_scroll_direction::none;
        if (auto_scroll_timer_ != 0)
        {
            assert(window != nullptr);
            (void)::KillTimer(window, auto_scroll_timer_);
            auto_scroll_timer_ = 0;
        }
    }

    void invalidate(corehost::console::console_context &context) noexcept
    {
        context.state().clear_selection();
        virtual_selection_.active = false;
        selecting_ = false;
        click_count_ = 0;
        auto_scroll_direction_ = selection_auto_scroll_direction::none;
    }

    void sync_to_kernel(corehost::console::console_context &context) noexcept
    {
        const auto history = context.screen().history_size();
        if (virtual_selection_.active && virtual_selection_.anchor_y >= history &&
            virtual_selection_.caret_y >= history)
        {
            context.state().set_selection(virtual_selection_.anchor_x, virtual_selection_.anchor_y - history,
                                          virtual_selection_.caret_x, virtual_selection_.caret_y - history,
                                          context.screen().width(), context.screen().height(), virtual_selection_.mode);
        }
        else
        {
            context.state().clear_selection();
        }
    }

    [[nodiscard]] static bool is_word_at(const corehost::console::console_context &context, std::size_t column,
                                         std::size_t virtual_y, std::size_t history) noexcept
    {
        if (virtual_y < history)
        {
            const auto line = context.screen().history_line(virtual_y);
            const auto cell = column < line.size() ? line[column] : screen::cell::blank(screen::default_cell_style);
            return !cell.is_blank() && !is_white_space(cell.primary());
        }
        const auto cell = context.screen().at(column, virtual_y - history);
        return !cell.is_blank() && !is_white_space(cell.primary());
    }

    void select_word(corehost::console::console_context &context, std::size_t x, std::size_t virtual_y)
    {
        const auto columns = context.screen().width();
        const auto history = context.screen().history_size();
        if (!is_word_at(context, x, virtual_y, history))
        {
            return;
        }
        auto begin = x;
        auto end = x;
        while (begin > 0 && is_word_at(context, begin - 1, virtual_y, history))
        {
            --begin;
        }
        while (end + 1 < columns && is_word_at(context, end + 1, virtual_y, history))
        {
            ++end;
        }
        virtual_selection_ = {.active = true,
                              .mode = corehost::console::selection_mode::text,
                              .anchor_x = interop::to_column_count(begin),
                              .anchor_y = interop::to_virtual_row_index(virtual_y),
                              .caret_x = interop::to_column_count(end),
                              .caret_y = interop::to_virtual_row_index(virtual_y)};
        sync_to_kernel(context);
    }

    static constexpr UINT_PTR selection_auto_scroll_timer_id = 2;

    corehost::console::selection_range virtual_selection_{};
    corehost::screen::history_layout_generation_value selection_history_generation_{};
    bool selecting_{};
    bool alternate_active_{};
    interop::dip selection_anchor_x_{};
    interop::dip selection_anchor_y_{};
    interop::dip selection_mouse_x_{};
    interop::dip selection_mouse_y_{};

    interop::column_count last_click_x_{};
    interop::row_count last_click_y_{};
    std::uint64_t last_click_time_{};
    int click_count_{};

    selection_auto_scroll_direction auto_scroll_direction_{selection_auto_scroll_direction::none};
    UINT_PTR auto_scroll_timer_{};
};
} // namespace corehost::window

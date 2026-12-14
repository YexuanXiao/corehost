#pragma once

#include "libconfig/config.hpp"
#include "libconsole/console_context.hpp"
#include "libinterop/cell_geometry.hpp"
#include "libinterop/window_geometry.hpp"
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
// console lock while invoking the interaction methods; this class stores no
// context, renderer, config, client-size, DPI or window references.
class window_selection final
{
  public:
    window_selection() = default;

    template <typename Renderer>
    void on_mouse(corehost::console::console_context &context, Renderer &renderer, const config::mouse_config &mouse,
                  interop::window_extent client_size, UINT dpi, HWND window, interop::window_offset x,
                  interop::window_offset y, bool button_down, bool moved)
    {
        selection_mouse_x_ = x;
        selection_mouse_y_ = y;
        const auto client_width = static_cast<std::size_t>(std::max<interop::window_dimension>(0, client_size.width));
        const auto client_height = static_cast<std::size_t>(std::max<interop::window_dimension>(0, client_size.height));
        if (client_width == 0 || client_height == 0)
        {
            stop_auto_scroll(window);
            return;
        }

        const auto columns = context.screen().width();
        const auto rows = context.screen().height();
        assert(columns != 0 && rows != 0);
        const auto layout = renderer.presented_layout(dpi);
        const auto cell =
            layout.cell_at(static_cast<float>(std::max<int>(0, x)), static_cast<float>(std::max<int>(0, y)));
        const auto cell_x =
            static_cast<std::int32_t>(std::min<std::size_t>(static_cast<std::size_t>(columns) - 1, cell.x));
        const auto cell_y =
            static_cast<std::int32_t>(std::min<std::size_t>(static_cast<std::size_t>(rows) - 1, cell.y));

        const auto presented = renderer.presented_scroll();
        const auto scroll_row = std::min(presented.row, presented.history);
        const auto view_top = presented.history - scroll_row;
        const auto virtual_y = std::min<std::size_t>(static_cast<std::size_t>(presented.history) + rows - 1,
                                                     static_cast<std::size_t>(view_top) + cell_y);

        if (button_down && !moved && !selecting_)
        {
            const auto now = ::GetTickCount64();
            const bool same = cell_x == last_click_x_ && cell_y == last_click_y_ &&
                              now - last_click_time_ <= static_cast<std::uint64_t>(::GetDoubleClickTime());
            click_count_ = same ? click_count_ + 1 : 1;
            last_click_time_ = now;
            last_click_x_ = interop::to_column_count(static_cast<std::size_t>(cell_x));
            last_click_y_ = interop::to_row_count(static_cast<std::size_t>(cell_y));

            if (click_count_ == 2 && mouse.selection_double_click)
            {
                select_word(context, static_cast<std::size_t>(cell_x), virtual_y);
                return;
            }
            if (click_count_ >= 3)
            {
                if (mouse.selection_triple_click)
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
            selection_anchor_pixel_x_ = x;
            selection_anchor_pixel_y_ = y;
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
            const auto dx = static_cast<float>(x - selection_anchor_pixel_x_);
            const auto dy = static_cast<float>(y - selection_anchor_pixel_y_);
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
        update_auto_scroll_state(context, renderer, mouse, client_size, layout.cell_height(), window);
    }

    template <typename Renderer>
    void on_auto_scroll_timer(corehost::console::console_context &context, Renderer &renderer,
                              const config::mouse_config &mouse, interop::window_extent client_size, UINT dpi,
                              HWND window)
    {
        if (auto_scroll_timer_ == 0)
        {
            return;
        }
        const auto previous_direction = auto_scroll_direction_;
        on_mouse(context, renderer, mouse, client_size, dpi, window, selection_mouse_x_, selection_mouse_y_, true,
                 true);
        if (auto_scroll_timer_ == 0 || auto_scroll_direction_ == selection_auto_scroll_direction::none)
        {
            return;
        }
        // A direction change already scrolled immediately inside on_mouse();
        // an unchanged direction needs this timer's one-row request.
        if (auto_scroll_direction_ == previous_direction)
        {
            request_auto_scroll(renderer, auto_scroll_direction_);
        }
    }

    void on_alternate_screen_changed(HWND window) noexcept
    {
        stop_auto_scroll(window);
    }

    void clear(corehost::console::console_context &context, HWND window) noexcept
    {
        context.state().clear_selection();
        virtual_selection_.active = false;
        selecting_ = false;
        click_count_ = 0;
        stop_auto_scroll(window);
    }

    [[nodiscard]] bool has_selection(const corehost::console::console_context &context) const noexcept
    {
        // A selection can live only in virtual coordinates when it includes
        // scrollback; the console state can only represent visible rows.
        return virtual_selection_.active || context.state().selection().active;
    }

    bool text_into(corehost::console::console_context &context, std::u16string &text) const
    {
        text.clear();
        if (virtual_selection_.active)
        {
            corehost::console::selection_text_into(context.screen(), virtual_selection_, text);
        }
        else if (context.state().selection().active)
        {
            context.state().selected_text_into(context.screen(), text);
        }
        else
        {
            return false;
        }
        if (text.empty())
        {
            LOG2("copy shortcut produced empty text");
            return false;
        }
        LOG2("copy shortcut text length=%zu", text.size());
        return true;
    }

    [[nodiscard]] const corehost::console::selection_range *renderer_override() const noexcept
    {
        return virtual_selection_.active ? &virtual_selection_ : nullptr;
    }

    // UIA selection uses virtual (history + visible) rows. It can run on the
    // UIA thread, so it must not call KillTimer here; a pending timer stops on
    // its next window-thread tick after selecting_ is cleared.
    void select_virtual_range(corehost::console::console_context &context, std::size_t anchor_x, std::size_t anchor_y,
                              std::size_t caret_x, std::size_t caret_y, corehost::console::selection_mode mode) noexcept
    {
        const auto columns = static_cast<std::size_t>(context.screen().width());
        const auto rows = static_cast<std::size_t>(context.screen().height());
        assert(columns != 0 && rows != 0);
        const auto history = context.screen().history_size();
        if (columns == 0 || rows == 0)
        {
            context.state().clear_selection();
            virtual_selection_.active = false;
            return;
        }
        const auto max_x = columns - 1;
        const auto max_y = history + rows - 1;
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
        const corehost::console::console_context &context, const config::mouse_config &mouse,
        interop::window_extent client_size, float cell_height) const noexcept
    {
        if (!selecting_ || !virtual_selection_.active || context.screen().alternate_active() ||
            mouse.selection_auto_scroll_interval_ms == 0 || mouse.selection_auto_scroll_edge_rows == 0)
        {
            return selection_auto_scroll_direction::none;
        }
        return selection_auto_scroll_at(selection_mouse_y_, client_size.height, cell_height,
                                        mouse.selection_auto_scroll_edge_rows);
    }

    template <typename Renderer>
    void update_auto_scroll_state(corehost::console::console_context &context, Renderer &renderer,
                                  const config::mouse_config &mouse, interop::window_extent client_size,
                                  float cell_height, HWND window)
    {
        const auto direction = auto_scroll_direction(context, mouse, client_size, cell_height);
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
            auto_scroll_timer_ =
                ::SetTimer(window, selection_auto_scroll_timer_id, mouse.selection_auto_scroll_interval_ms, nullptr);
            if (auto_scroll_timer_ == 0)
            {
                auto_scroll_direction_ = selection_auto_scroll_direction::none;
                return;
            }
        }
        if (direction_changed)
        {
            request_auto_scroll(renderer, direction);
        }
    }

    template <typename Renderer>
    static void request_auto_scroll(Renderer &renderer, selection_auto_scroll_direction direction) noexcept
    {
        if (direction == selection_auto_scroll_direction::up)
        {
            renderer.scroll_by_rows(1.0);
        }
        else if (direction == selection_auto_scroll_direction::down)
        {
            renderer.scroll_by_rows(-1.0);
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
            return !cell.is_blank() && cell.primary() != u' ';
        }
        const auto cell = context.screen().at(column, virtual_y - history);
        return !cell.is_blank() && cell.primary() != u' ';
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
    bool selecting_{};
    interop::window_offset selection_anchor_pixel_x_{};
    interop::window_offset selection_anchor_pixel_y_{};
    interop::window_offset selection_mouse_x_{};
    interop::window_offset selection_mouse_y_{};

    interop::column_count last_click_x_{};
    interop::row_count last_click_y_{};
    std::uint64_t last_click_time_{};
    int click_count_{};

    selection_auto_scroll_direction auto_scroll_direction_{selection_auto_scroll_direction::none};
    UINT_PTR auto_scroll_timer_{};
};
} // namespace corehost::window

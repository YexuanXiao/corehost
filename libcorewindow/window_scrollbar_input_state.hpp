#pragma once

#include "libinterop/render_geometry.hpp"
#include "libscrollbar/scrollbar.hpp"

#include <Windows.h>

#include <cassert>
#include <cstddef>
#include <cstdint>

namespace corehost::window
{

// Owns the scrollbar's pointer/focus interaction state. The app supplies the
// current viewport/scroll inputs and applies the resulting scroll operations.
class window_scrollbar_input_state
{
  public:
    enum class key_action : std::uint8_t
    {
        none,
        line_up,
        line_down,
        page_up,
        page_down,
        home,
        end,
    };

    enum class press_action : std::uint8_t
    {
        none,
        drag,
        line_up,
        line_down,
        page_up,
        page_down,
        track_jump,
    };

    [[nodiscard]] bool hovered() const noexcept
    {
        return hovered_;
    }

    [[nodiscard]] bool focused() const noexcept
    {
        return focused_;
    }

    [[nodiscard]] bool dragging() const noexcept
    {
        return dragging_;
    }

    [[nodiscard]] bool update_hover(std::size_t history, bool alternate, float client_width, float client_height,
                                    interop::dip x, interop::dip y) noexcept
    {
        bool hovered = history != 0 && !alternate && client_width > 0.0f && x >= 0.0f && y >= 0.0f &&
                       x >= client_width - hover_width && y < client_height;
        if (dragging_)
        {
            hovered = true;
        }
        if (hovered == hovered_)
        {
            return false;
        }
        hovered_ = hovered;
        return true;
    }

    void set_focused(bool focused) noexcept
    {
        focused_ = focused;
    }

    [[nodiscard]] bool update_alternate(bool alternate) noexcept
    {
        if (alternate == alternate_active_)
        {
            return false;
        }
        alternate_active_ = alternate;
        return true;
    }

    [[nodiscard]] press_action press(scrollbar::hit_target hit, bool shift, interop::dip mouse_y) noexcept
    {
        if (hit == scrollbar::hit_target::none)
        {
            set_focused(false);
            end_drag();
            return press_action::none;
        }
        set_focused(true);
        if (hit == scrollbar::hit_target::thumb)
        {
            start_drag(mouse_y);
            return press_action::drag;
        }
        if (hit == scrollbar::hit_target::arrow_up)
        {
            return press_action::line_up;
        }
        if (hit == scrollbar::hit_target::arrow_down)
        {
            return press_action::line_down;
        }
        if (shift)
        {
            return press_action::track_jump;
        }
        if (hit == scrollbar::hit_target::above_thumb)
        {
            return press_action::page_up;
        }
        if (hit == scrollbar::hit_target::below_thumb)
        {
            return press_action::page_down;
        }
        return press_action::none;
    }

    [[nodiscard]] key_action key_action_for(std::uint32_t virtual_key, bool control, bool alt, std::size_t history,
                                            bool alternate) const noexcept
    {
        if (!focused_ || control || alt || history == 0 || alternate)
        {
            return key_action::none;
        }
        switch (virtual_key)
        {
        case VK_UP:
            return key_action::line_up;
        case VK_DOWN:
            return key_action::line_down;
        case VK_PRIOR:
            return key_action::page_up;
        case VK_NEXT:
            return key_action::page_down;
        case VK_HOME:
            return key_action::home;
        case VK_END:
            return key_action::end;
        default:
            return key_action::none;
        }
    }

    void start_drag(interop::dip y) noexcept
    {
        dragging_ = true;
        drag_last_y_ = y;
    }

    void end_drag() noexcept
    {
        dragging_ = false;
    }

    [[nodiscard]] interop::dip drag_delta(interop::dip y) noexcept
    {
        assert(dragging_);
        const auto delta = drag_last_y_ - y;
        drag_last_y_ = y;
        return delta;
    }

    void clear_focus_and_drag() noexcept
    {
        focused_ = false;
        dragging_ = false;
    }

    [[nodiscard]] bool clear() noexcept
    {
        const auto was_dragging = dragging_;
        hovered_ = false;
        focused_ = false;
        dragging_ = false;
        return was_dragging;
    }

  private:
    // The pointer target intentionally includes a small margin outside the
    // visual scrollbar; keep the existing 20px target until behavior changes.
    static constexpr interop::dip hover_width = 20.0f;

    interop::dip drag_last_y_{};
    bool hovered_{};
    bool focused_{};
    bool dragging_{};
    bool alternate_active_{};
};

} // namespace corehost::window

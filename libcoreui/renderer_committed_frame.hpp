#pragma once

#include "libconfig/config.hpp"
#include "renderer_view.hpp"
#include "renderer_wait_timeout.hpp"
#include "utility/raw_buffer.hpp"

#include <algorithm>
#include <cstddef>
#include <string_view>

namespace corehost::window
{
// State from the last frame that was actually committed for painting. Input
// frame snapshots are temporary; this object provides stable storage for
// comparisons, cursor damage, IME composition and blink decisions.
class renderer_committed_frame
{
  public:
    [[nodiscard]] bool cursor_changed(screen::coord position,
                                      const corehost::console::cursor_state &appearance) const noexcept
    {
        return cursor_position_ != position || !same_cursor_appearance(cursor_appearance_, appearance);
    }

    [[nodiscard]] bool selection_changed(const corehost::console::selection_range &next) const noexcept
    {
        return !same_selection(selection_, next);
    }

    [[nodiscard]] bool focus_changed(bool next) const noexcept
    {
        return focused_ != next;
    }

    [[nodiscard]] bool blink_changed(bool next) const noexcept
    {
        return blink_on_ != next;
    }

    [[nodiscard]] bool text_blink_changed(bool next) const noexcept
    {
        return has_blinking_text_ && text_blink_on_ != next;
    }

    [[nodiscard]] bool composition_changed(std::u16string_view next) const noexcept
    {
        return std::u16string_view{composition_.data(), composition_.size()} != next;
    }

    void commit(screen::coord cursor_position, const corehost::console::cursor_state &cursor_appearance,
                const corehost::console::selection_range &selection, std::u16string_view composition, bool focused,
                bool blink_on, bool text_blink_on)
    {
        previous_cursor_position_ = cursor_position_;
        previous_cursor_appearance_ = cursor_appearance_;
        cursor_position_ = cursor_position;
        cursor_appearance_ = cursor_appearance;
        previous_selection_ = selection_;
        selection_ = selection;

        // resize+copy reuses the existing raw buffer instead of assigning a
        // fresh string and allocating on every IME update.
        if (std::u16string_view{composition_.data(), composition_.size()} != composition)
        {
            composition_.resize(composition.size());
            std::copy(composition.begin(), composition.end(), composition_.begin());
        }
        composition_x_ = cursor_position.x;
        composition_y_ = cursor_position.y;

        focused_ = focused;
        blink_on_ = blink_on;
        text_blink_on_ = text_blink_on;
    }

    [[nodiscard]] DWORD wait_timeout(const config::corehost_config &config, interop::scroll_render scroll_pixels,
                                     std::uint64_t cursor_blink_origin = 0) const noexcept
    {
        return renderer_wait::blink_timeout(config, has_blinking_text_, focused_, cursor_appearance_,
                                            !composition_.empty() || scroll_pixels != 0.0, cursor_blink_origin);
    }

    [[nodiscard]] bool cursor_visible(interop::scroll_render scroll_pixels) const noexcept
    {
        return cursor_appearance_.visible && focused_ && scroll_pixels == 0.0 && composition_.empty() &&
               (cursor_appearance_.blinking ? blink_on_ : true);
    }

    [[nodiscard]] screen::coord previous_cursor_position() const noexcept
    {
        return previous_cursor_position_;
    }

    [[nodiscard]] const corehost::console::cursor_state &previous_cursor_appearance() const noexcept
    {
        return previous_cursor_appearance_;
    }

    [[nodiscard]] const corehost::console::selection_range &previous_selection() const noexcept
    {
        return previous_selection_;
    }

    [[nodiscard]] screen::coord cursor_position() const noexcept
    {
        return cursor_position_;
    }

    [[nodiscard]] const corehost::console::cursor_state &cursor_appearance() const noexcept
    {
        return cursor_appearance_;
    }

    [[nodiscard]] std::u16string_view composition() const noexcept
    {
        return {composition_.data(), composition_.size()};
    }

    [[nodiscard]] std::size_t composition_x() const noexcept
    {
        return composition_x_;
    }

    [[nodiscard]] std::size_t composition_y() const noexcept
    {
        return composition_y_;
    }

    [[nodiscard]] bool text_blink_on() const noexcept
    {
        return text_blink_on_;
    }

    void update_blinking_text(bool rebuild_all, bool any_blinking) noexcept
    {
        has_blinking_text_ = rebuild_all ? any_blinking : (has_blinking_text_ || any_blinking);
    }

  private:
    screen::coord previous_cursor_position_{};
    corehost::console::cursor_state previous_cursor_appearance_{};
    screen::coord cursor_position_{};
    corehost::console::cursor_state cursor_appearance_{};
    corehost::console::selection_range selection_;
    corehost::console::selection_range previous_selection_;
    utility::raw_u16buffer composition_;
    std::size_t composition_x_{};
    std::size_t composition_y_{};
    bool focused_{true};
    bool blink_on_{true};
    bool text_blink_on_{true};
    bool has_blinking_text_{};
};
} // namespace corehost::window

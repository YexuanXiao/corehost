#pragma once

#include "config.hpp"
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
class renderer_committed_frame final
{
  public:
    [[nodiscard]] bool cursor_changed(const renderer_cursor &next) const noexcept
    {
        return !same_cursor(cursor_, next);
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
        return text_blink_on_ != next;
    }

    [[nodiscard]] bool composition_changed(std::u16string_view next) const noexcept
    {
        return std::u16string_view{composition_.data(), composition_.size()} != next;
    }

    void commit(const renderer_cursor &cursor, const corehost::console::selection_range &selection,
                std::u16string_view composition, bool focused, bool blink_on, bool text_blink_on)
    {
        previous_cursor_ = cursor_;
        cursor_ = cursor;
        selection_ = selection;

        // resize+copy reuses the existing raw buffer instead of assigning a
        // fresh string and allocating on every IME update.
        composition_.resize(composition.size());
        std::copy(composition.begin(), composition.end(), composition_.begin());
        composition_x_ = cursor.position.x;
        composition_y_ = cursor.position.y;

        focused_ = focused;
        blink_on_ = blink_on;
        text_blink_on_ = text_blink_on;
    }

    [[nodiscard]] DWORD wait_timeout(const config::corehost_config &config, double scroll_pixels) const noexcept
    {
        return renderer_wait::blink_timeout(config, has_blinking_text_, focused_, cursor_.appearance,
                                            !composition_.empty() || scroll_pixels != 0.0);
    }

    [[nodiscard]] bool cursor_visible(double scroll_pixels) const noexcept
    {
        return cursor_.appearance.visible && focused_ && scroll_pixels == 0.0 && composition_.empty() &&
               (cursor_.appearance.blinking ? blink_on_ : true);
    }

    [[nodiscard]] const renderer_cursor &previous_cursor() const noexcept
    {
        return previous_cursor_;
    }

    [[nodiscard]] const renderer_cursor &cursor() const noexcept
    {
        return cursor_;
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
    renderer_cursor previous_cursor_{};
    renderer_cursor cursor_{};
    corehost::console::selection_range selection_;
    utility::raw_u16buffer composition_;
    std::size_t composition_x_{};
    std::size_t composition_y_{};
    bool focused_{true};
    bool blink_on_{true};
    bool text_blink_on_{true};
    bool has_blinking_text_{};
};
} // namespace corehost::window

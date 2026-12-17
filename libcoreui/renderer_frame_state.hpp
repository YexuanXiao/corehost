#pragma once

#include "renderer_view.hpp"

#include <Windows.h>

namespace corehost::window
{
// State from the last frame recorded for processing. record() advances the
// baseline during frame processing and does not wait for Present, so this is
// not "the last successfully presented frame". Input frame snapshots are
// temporary; this object provides stable previous/current state for change
// detection, cursor/selection damage and text blink flags.
class renderer_frame_state
{
  public:
    [[nodiscard]] bool cursor_changed(screen::coord position,
                                      const corehost::console::cursor_state &appearance) const noexcept
    {
        return cursor_position_ != position || cursor_appearance_ != appearance;
    }

    [[nodiscard]] bool selection_changed(const corehost::console::selection_range &next) const noexcept
    {
        return selection_ != next;
    }

    [[nodiscard]] bool focus_changed(bool next) const noexcept
    {
        return focused_ != next;
    }

    [[nodiscard]] bool blink_changed(bool next) const noexcept
    {
        return blink_on_ != next;
    }

    [[nodiscard]] bool text_blink_changed(bool has_blinking_text, bool next) const noexcept
    {
        return has_blinking_text && text_blink_on_ != next;
    }

    [[nodiscard]] bool dpi_changed(UINT next) const noexcept
    {
        return dpi_ != next;
    }

    void record(screen::coord cursor_position, const corehost::console::cursor_state &cursor_appearance,
                const corehost::console::selection_range &selection, bool focused, bool blink_on, bool text_blink_on,
                UINT dpi)
    {
        previous_cursor_position_ = cursor_position_;
        cursor_position_ = cursor_position;
        cursor_appearance_ = cursor_appearance;
        previous_selection_ = selection_;
        selection_ = selection;

        focused_ = focused;
        blink_on_ = blink_on;
        text_blink_on_ = text_blink_on;
        dpi_ = dpi;
    }

    [[nodiscard]] screen::coord previous_cursor_position() const noexcept
    {
        return previous_cursor_position_;
    }

    [[nodiscard]] const corehost::console::selection_range &previous_selection() const noexcept
    {
        return previous_selection_;
    }

    [[nodiscard]] const corehost::console::selection_range &selection() const noexcept
    {
        return selection_;
    }

    [[nodiscard]] screen::coord cursor_position() const noexcept
    {
        return cursor_position_;
    }

    [[nodiscard]] const corehost::console::cursor_state &cursor_appearance() const noexcept
    {
        return cursor_appearance_;
    }

    [[nodiscard]] bool focused() const noexcept
    {
        return focused_;
    }

    [[nodiscard]] bool blink_on() const noexcept
    {
        return blink_on_;
    }

    [[nodiscard]] bool text_blink_on() const noexcept
    {
        return text_blink_on_;
    }

  private:
    screen::coord previous_cursor_position_{};
    screen::coord cursor_position_{};
    corehost::console::cursor_state cursor_appearance_{};
    corehost::console::selection_range selection_;
    corehost::console::selection_range previous_selection_;
    bool focused_{true};
    bool blink_on_{true};
    bool text_blink_on_{true};
    UINT dpi_{};
};
} // namespace corehost::window

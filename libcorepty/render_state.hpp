#pragma once

#include "console_state.hpp"
#include "control.hpp"
#include "screen_buffer.hpp"
#include "viewport.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace corehost::corepty
{

[[nodiscard]] inline std::size_t trim_row_for_scroll(const screen::screen_buffer &screen, std::size_t scroll_lines)
{
    if (scroll_lines == 0)
        return static_cast<std::size_t>(-1);
    const auto origin = screen.viewport_origin();
    const auto size = screen.viewport_size();
    return static_cast<std::size_t>(origin.y + size.y - static_cast<std::int32_t>(scroll_lines));
}

inline void note_terminal_cursor(console::console_state &state, const screen::screen_buffer &screen,
                                 screen::coord cursor) noexcept
{
    const auto origin = screen.viewport_origin();
    state.note_terminal_cursor(cursor.x - origin.x, cursor.y - origin.y);
}

enum class render_frame_kind : std::uint8_t
{
    none,
    incremental,
    full,
};

// All render-relevant state is consumed exactly once into this snapshot. Fields
// are private so a frame can only be projected from take(), never assembled by
// an output path.
class render_snapshot
{
  public:
    render_snapshot() = delete;
    render_snapshot(const render_snapshot &) = delete;
    render_snapshot &operator=(const render_snapshot &) = delete;
    render_snapshot(render_snapshot &&) noexcept = default;
    render_snapshot &operator=(render_snapshot &&) noexcept = default;

    [[nodiscard]] static render_snapshot take(screen::screen_buffer &screen, console::console_state &console) noexcept;

    template <typename SessionState>
    [[nodiscard]] static render_snapshot take(screen::screen_buffer &screen, console::console_state &console,
                                              SessionState &session) noexcept;

    [[nodiscard]] static render_snapshot from_flags(std::size_t scroll_lines, bool alternate_changed,
                                                    bool viewport_changed, bool damage, bool cursor_changed,
                                                    bool cursor_attributes_changed) noexcept
    {
        return render_snapshot{scroll_lines, alternate_changed, viewport_changed,
                               damage,       cursor_changed,    cursor_attributes_changed};
    }

    [[nodiscard]] render_frame_kind kind() const noexcept
    {
        if (alternate_changed_ || viewport_changed_)
            return render_frame_kind::full;
        if (scroll_lines_ != 0 || damage_ || cursor_changed_ || cursor_attributes_changed_)
            return render_frame_kind::incremental;
        return render_frame_kind::none;
    }

    [[nodiscard]] std::size_t scroll_lines() const noexcept
    {
        return scroll_lines_;
    }

    [[nodiscard]] bool cursor_attributes_changed() const noexcept
    {
        return cursor_attributes_changed_;
    }

  private:
    render_snapshot(std::size_t scroll_lines, bool alternate_changed, bool viewport_changed, bool damage,
                    bool cursor_changed, bool cursor_attributes_changed) noexcept
        : scroll_lines_{scroll_lines}, alternate_changed_{alternate_changed}, viewport_changed_{viewport_changed},
          damage_{damage}, cursor_changed_{cursor_changed}, cursor_attributes_changed_{cursor_attributes_changed}
    {
    }

    std::size_t scroll_lines_{};
    bool alternate_changed_{};
    bool viewport_changed_{};
    bool damage_{};
    bool cursor_changed_{};
    bool cursor_attributes_changed_{};
};

inline render_snapshot render_snapshot::take(screen::screen_buffer &screen, console::console_state &console) noexcept
{
    return render_snapshot{screen.take_scroll_up(),
                           false,
                           false,
                           screen.has_damage(),
                           console.take_cursor_changed(),
                           console.take_cursor_attributes_changed()};
}

template <typename SessionState>
render_snapshot render_snapshot::take(screen::screen_buffer &screen, console::console_state &console,
                                      SessionState &session) noexcept
{
    auto snapshot = take(screen, console);
    snapshot.alternate_changed_ = session.take_alternate_changed();
    snapshot.viewport_changed_ = session.take_viewport_changed();
    return snapshot;
}

inline void render_snapshot_frame(const render_snapshot &snapshot, screen::screen_buffer &screen,
                                  console::console_state &console, vtserializer::byte_buffer &output,
                                  bool move_cursor = true)
{
    const auto cursor = screen.cursor_position();
    const auto scroll_lines = snapshot.scroll_lines();
    if (!screen.alternate_active() && scroll_lines != 0)
    {
        const auto viewport_height = static_cast<unsigned>(std::max<std::int32_t>(screen.viewport_size().y, 1));
        vtserializer::append_cup(output, viewport_height - 1, 0);
        for (std::size_t line = 0; line < scroll_lines; ++line)
        {
            output.append_text(u8"\r\n");
        }
        console.invalidate_terminal_cursor();
        if (snapshot.kind() == render_frame_kind::full)
        {
            vtserializer::render_viewport(output, screen, cursor, &console, false, move_cursor, false);
        }
        else
        {
            vtserializer::render_damage(output, screen, cursor, &console, trim_row_for_scroll(screen, scroll_lines),
                                        false, move_cursor);
        }
        screen.clear_damage();
        note_terminal_cursor(console, screen, cursor);
        if (snapshot.cursor_attributes_changed())
        {
            vtserializer::append_cursor_visibility(output, console.cursor().visible);
            vtserializer::append_cursor_shape(output, console.cursor().style, console.cursor().blinking,
                                              console.cursor().default_shape);
        }
        return;
    }
    switch (snapshot.kind())
    {
    case render_frame_kind::full:
        vtserializer::render_viewport(output, screen, cursor, &console, false, move_cursor);
        screen.clear_damage();
        note_terminal_cursor(console, screen, cursor);
        break;
    case render_frame_kind::incremental:
        if (snapshot.scroll_lines() != 0)
            vtserializer::append_scroll_up(output, static_cast<unsigned>(snapshot.scroll_lines()));
        vtserializer::render_damage(output, screen, cursor, &console,
                                    trim_row_for_scroll(screen, snapshot.scroll_lines()), false, move_cursor);
        screen.clear_damage();
        note_terminal_cursor(console, screen, cursor);
        break;
    case render_frame_kind::none:
        break;
    }
    if (snapshot.cursor_attributes_changed())
    {
        vtserializer::append_cursor_visibility(output, console.cursor().visible);
        vtserializer::append_cursor_shape(output, console.cursor().style, console.cursor().blinking,
                                          console.cursor().default_shape);
    }
}

inline void render_full_viewport(screen::screen_buffer &screen, console::console_state &console,
                                 vtserializer::byte_buffer &output)
{
    const auto snapshot = render_snapshot::take(screen, console);
    const auto cursor = screen.cursor_position();
    vtserializer::render_viewport(output, screen, cursor, &console, false);
    screen.clear_damage();
    note_terminal_cursor(console, screen, cursor);
    if (snapshot.cursor_attributes_changed())
    {
        vtserializer::append_cursor_visibility(output, console.cursor().visible);
        vtserializer::append_cursor_shape(output, console.cursor().style, console.cursor().blinking,
                                          console.cursor().default_shape);
    }
}

inline void commit_direct_output(screen::screen_buffer &screen, console::console_state &console) noexcept
{
    (void)screen.take_scroll_up();
    screen.clear_damage();
    (void)console.take_cursor_changed();
    const auto cursor = screen.cursor_position();
    note_terminal_cursor(console, screen, cursor);
}

template <typename SessionState>
inline void consume_render_state_after_raw(screen::screen_buffer &screen, console::console_state &console,
                                           SessionState &session, vtserializer::byte_buffer &output)
{
    // Raw VT output already contains the application's own DECTCEM/DECSCUSR
    // sequences. Emitting a second cursor visibility/shape here would override
    // the application's reset (edit.exe's "0 q") with corehost's internal
    // block-cursor state, producing a wide, profile-colored cursor.
    (void)render_snapshot::take(screen, console, session);
    screen.clear_damage();
    console.invalidate_terminal_cursor();
}

inline void render_pending_screen(screen::screen_buffer &screen, console::console_state &console,
                                  vtserializer::byte_buffer &output)
{
    render_snapshot_frame(render_snapshot::take(screen, console), screen, console, output);
}

template <typename SessionState>
inline void render_pending(screen::screen_buffer &screen, console::console_state &console, SessionState &session,
                           vtserializer::byte_buffer &output, bool move_cursor = true)
{
    render_snapshot_frame(render_snapshot::take(screen, console, session), screen, console, output, move_cursor);
}

} // namespace corehost::corepty

#pragma once

#include "libvtparser/vt_parser.hpp"
#include "libvtparser/kitty.hpp"
#include "libvtparser/sixel.hpp"
#include "sixel_decoder.hpp"
#include "utility/log.hpp"

#include "libconsolestate/console_state.hpp"
#include "utility/raw_buffer.hpp"
#include "libscreen/screen_buffer.hpp"

#include <libunicode/convert.h>

#include <bit>
#include <algorithm>
#include <array>
#include <cassert>
#include <iterator>
#include <string>

namespace corehost::vtstate
{

namespace detail
{
// Applies one SGR attribute to `style`. A free function keeps the SGR switch free
// of a capturing closure while still taking the style by reference.
inline void set_style_attribute(screen::text_style &style, screen::text_style_attribute attribute,
                                bool enabled) noexcept
{
    const auto bit = screen::text_style_attribute_bit(attribute);
    if (enabled)
    {
        style.attributes |= bit;
    }
    else
    {
        style.attributes &= static_cast<std::uint16_t>(~bit);
    }
}

enum class cursor_axis_kind : std::uint8_t
{
    relative,
    absolute,
};

struct cursor_axis_offset
{
    cursor_axis_kind kind{cursor_axis_kind::relative};
    int value{};
};

[[nodiscard]] constexpr cursor_axis_offset cursor_relative(int value) noexcept
{
    return {cursor_axis_kind::relative, value};
}

[[nodiscard]] constexpr cursor_axis_offset cursor_absolute(int value) noexcept
{
    return {cursor_axis_kind::absolute, value};
}
} // namespace detail

// Applies parser text messages to libscreen. The UTF-16 conversion buffer is
// retained across calls so contiguous VT text does not allocate per message.
class state_applier
{
  public:
    state_applier() noexcept = default;

    [[nodiscard]] static char16_t line_drawing(char16_t value) noexcept
    {
        static constexpr char16_t table[] = {
            u' ',      u'\u25C6', u'\u2592', u'\u2409', u'\u240C', u'\u240D', u'\u240A', u'\u00B0',
            u'\u00B1', u'\u2424', u'\u240B', u'\u2518', u'\u2510', u'\u250C', u'\u2514', u'\u253C',
            u'\u23BA', u'\u23BB', u'\u2500', u'\u23BC', u'\u23BD', u'\u251C', u'\u2524', u'\u2534',
            u'\u252C', u'\u2502', u'\u2264', u'\u2265', u'\u03C0', u'\u2260', u'\u00A3', u'\u00B7'};
        if (value >= 0x5F && value <= 0x7E)
        {
            return table[value - 0x5F];
        }
        return value;
    }

    void apply_charset(bool line_drawing, console::console_state &state, std::uint8_t slot = 0) noexcept
    {
        state.designate_charset(slot,
                                line_drawing ? console::charset_kind::dec_line_drawing : console::charset_kind::ascii);
    }
    bool apply_image(std::u16string_view raw_sequence, screen::screen_buffer &buffer, console::console_state &state)
    {
        LOG2("apply_image raw=%zu", raw_sequence.size());
        screen::image_fragment fragment{};
        std::size_t columns = 1;
        std::size_t rows = 1;
        bool sixel_image = false;

        if (const auto kitty = vtparser::parse_kitty_graphics(raw_sequence); kitty.has_value() && kitty->image_id != 0)
        {
            fragment.image_id = kitty->image_id;
            fragment.placement_id = kitty->placement_id != 0 ? kitty->placement_id : kitty->image_id;
            fragment.source_width = kitty->width != 0 ? kitty->width : kitty->columns;
            fragment.source_height = kitty->height != 0 ? kitty->height : kitty->rows;
            columns = std::max<std::size_t>(kitty->columns, 1);
            rows = std::max<std::size_t>(kitty->rows, 1);
        }
        else if (const auto sixel = vtparser::parse_sixel(raw_sequence); sixel.has_value())
        {
            sixel_image = true;
            if (!state.private_mode_enabled(console::private_mode::sixel_display) &&
                (!state.in_horizontal_margins(buffer.cursor_x()) || buffer.cursor_y() > state.scroll_bottom()))
            {
                return false;
            }
            auto decoded = uisixel::decode(sixel->data);
            LOG2("sixel parsed w=%u h=%u decoded=%d", sixel->width, sixel->height, decoded.valid() ? 1 : 0);
            const auto image_id = state.next_sixel_image_id++;
            fragment.image_id = image_id;
            fragment.placement_id = image_id;
            fragment.source_width = decoded.valid() ? decoded.width : sixel->width;
            fragment.source_height = decoded.valid() ? decoded.height : sixel->height;
            columns = std::max<std::size_t>((fragment.source_width + 7) / 8, 1);
            rows = std::max<std::size_t>((fragment.source_height + 15) / 16, 1);
            if (decoded.valid())
            {
                screen::image_pixels pixels;
                pixels.width = decoded.width;
                pixels.height = decoded.height;
                pixels.rgba.assign(decoded.rgba.begin(), decoded.rgba.end());
                buffer.images().set_pixels(image_id, std::move(pixels));
            }
        }
        else
        {
            return false;
        }

        const auto fragment_id = buffer.images().intern(fragment);
        const auto original_x = buffer.cursor_x();
        const auto original_y = buffer.cursor_y();
        auto start_x = original_x;
        auto start_y = original_y;
        std::size_t cursor_x = std::min<std::size_t>(start_x + columns, buffer.width() - 1);
        std::size_t cursor_y = std::min<std::size_t>(start_y + rows - 1, buffer.height() - 1);
        bool move_cursor = true;

        if (sixel_image)
        {
            if (state.private_mode_enabled(console::private_mode::sixel_display))
            {
                // Display mode: clamp the image to the page and start at the
                // page origin. The text cursor is not moved.
                start_x = 0;
                start_y = 0;
                columns = std::min<std::size_t>(columns, buffer.width());
                rows = std::min<std::size_t>(rows, buffer.height());
                move_cursor = false;
            }
            else
            {
                const auto top = static_cast<std::size_t>(state.scroll_top());
                const auto bottom = static_cast<std::size_t>(state.scroll_bottom());
                const auto left = static_cast<std::size_t>(state.scroll_left());
                const auto right = static_cast<std::size_t>(state.scroll_right());
                if (start_x < left || start_x > right || start_y > bottom)
                {
                    return false;
                }
                columns = std::min(columns, right - start_x + 1);
                if (rows > 0 && start_y + rows > bottom + 1)
                {
                    const auto margin_height = bottom - top + 1;
                    const auto scroll = std::min(rows - (bottom + 1 - start_y), margin_height);
                    if (scroll != 0)
                    {
                        buffer.scroll_region_up(interop::make_cell_rect(left, interop::to_row_count(top),
                                                                        right - left + 1,
                                                                        interop::to_row_count(margin_height)),
                                                scroll, erase_style(buffer, state));
                        const auto available_space = start_y > top ? start_y - top : 0;
                        start_y -= std::min(scroll, available_space);
                    }
                }
                if (start_y < buffer.height())
                {
                    rows = std::min(rows, bottom + 1 - start_y);
                }
                cursor_x = original_x;
                cursor_y = std::min(start_y + rows - 1, bottom);
            }
        }

        if (start_x >= buffer.width() || start_y >= buffer.height() || columns == 0 || rows == 0)
        {
            return false;
        }
        for (std::size_t row = 0; row < rows; ++row)
        {
            for (std::size_t column = 0; column < columns; ++column)
            {
                (void)buffer.write_image(start_x + column, start_y + row, fragment_id, state.default_style,
                                         screen::cell_width::narrow);
            }
        }
        LOG2("image wrote x=%zu y=%zu cols=%zu rows=%zu image_table=%zu sixel=%d", start_x, start_y, columns, rows,
             buffer.images().size(), sixel_image ? 1 : 0);
        if (move_cursor)
        {
            buffer.set_cursor_position(cursor_x, cursor_y);
        }
        return true;
    }
    void apply_text(const vtparser::vt_message &message, screen::screen_buffer &buffer, console::console_state &state)
    {
        if (state.ambiguous_is_wide)
        {
            switch (state.measurement)
            {
            case config::text_measurement::console:
                apply_text_impl<config::text_measurement::console, true>(message, buffer, state);
                break;
            case config::text_measurement::wcswidth:
                apply_text_impl<config::text_measurement::wcswidth, true>(message, buffer, state);
                break;
            default:
                apply_text_impl<config::text_measurement::graphemes, true>(message, buffer, state);
                break;
            }
        }
        else
        {
            switch (state.measurement)
            {
            case config::text_measurement::console:
                apply_text_impl<config::text_measurement::console, false>(message, buffer, state);
                break;
            case config::text_measurement::wcswidth:
                apply_text_impl<config::text_measurement::wcswidth, false>(message, buffer, state);
                break;
            default:
                apply_text_impl<config::text_measurement::graphemes, false>(message, buffer, state);
                break;
            }
        }
    }

  public:
    void scroll_text_row(screen::screen_buffer &buffer, console::console_state &state,
                         screen::cell_style style) noexcept
    {
        scroll_margin_up(buffer, state, style);
    }

    [[nodiscard]] static char32_t last_codepoint(std::u16string_view text) noexcept
    {
        assert(!text.empty());
        const auto last = text.back();
        if (last < 0xDC00 || last > 0xDFFF || text.size() < 2)
        {
            return last;
        }
        const auto high = text[text.size() - 2];
        if (high < 0xD800 || high > 0xDBFF)
        {
            return last;
        }
        return 0x10000 + ((static_cast<char32_t>(high) - 0xD800) << 10) + (static_cast<char32_t>(last) - 0xDC00);
    }

    void apply_repeat_character(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                                console::console_state &state)
    {
        if (!state.has_previous_character)
        {
            return;
        }
        const auto count = message.payload.count.value;
        assert(count > 0);
        const auto codepoint = state.previous_character;

        std::array<char16_t, 2> units{};
        std::size_t unit_count = 1;
        if (codepoint <= 0xFFFF)
        {
            units[0] = static_cast<char16_t>(codepoint);
        }
        else
        {
            const auto value = codepoint - 0x10000;
            units[0] = static_cast<char16_t>(0xD800 + (value >> 10));
            units[1] = static_cast<char16_t>(0xDC00 + (value & 0x3FF));
            unit_count = 2;
        }

        utility::raw_u16string repeated;
        repeated.resize(static_cast<std::size_t>(count) * unit_count);
        for (std::size_t index = 0; index < static_cast<std::size_t>(count); ++index)
        {
            repeated[index * unit_count] = units[0];
            if (unit_count == 2)
            {
                repeated[index * unit_count + 1] = units[1];
            }
        }

        vtparser::vt_message repeated_message{};
        repeated_message.payload.text_run =
            vtparser::vt_text_payload{std::u16string_view{repeated.data(), repeated.size()}, false};
        apply_text(repeated_message, buffer, state);
    }

    template <config::text_measurement Mode, bool Ambiguous>
    void apply_text_impl(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                         console::console_state &state)
    {
        auto text = message.payload.text_run.text;
        const bool ascii = message.payload.text_run.ascii;
        if (state.line_drawing_charset)
        {
            text_.assign(text);
            for (auto &ch : text_)
            {
                ch = line_drawing(ch);
            }
            text = text_;
        }

        const auto text_size = text.size();

        auto cursor = screen::coord{
            static_cast<std::int32_t>(buffer.cursor_x()),
            static_cast<std::int32_t>(buffer.cursor_y()),
        };
        const auto width = buffer.width();
        const auto height = buffer.height();
        const auto style = state.default_style;
        const auto hyperlink = state.default_hyperlink;
        const auto flags = state.character_protected ? screen::cell_flags::protected_cell : screen::cell_flags::none;
        const bool line_drawing = state.line_drawing_charset;
        const auto margin_top = static_cast<std::int32_t>(state.scroll_top());
        const auto margin_bottom = static_cast<std::int32_t>(state.scroll_bottom());
        const auto margin_left = static_cast<std::int32_t>(state.scroll_left());
        const auto margin_right = static_cast<std::int32_t>(state.scroll_right());
        const auto horizontal_margins_set = margin_left != 0 || margin_right + 1 != static_cast<std::int32_t>(width);
        const auto vertical_margins_set = margin_top != 0 || margin_bottom + 1 != static_cast<std::int32_t>(height);
        assert(cursor.x >= 0 && cursor.y >= 0);

        std::size_t consumed = 0;
        // An ASCII text run can use the row fast path only when the DEC
        // row fast path only when the DEC graphics charset did not translate
        // the run into non-ASCII line-drawing codepoints first.
        assert(!text.empty());
        if (ascii && !line_drawing && !horizontal_margins_set && !vertical_margins_set)
        {
            const auto run = buffer.write_text_row_ascii(text, style, true, hyperlink, flags, state.insert_mode);
            consumed = run.consumed;
            if (run.needs_scroll)
            {
                const auto wrap_x =
                    (cursor.y >= margin_top && cursor.y <= margin_bottom && cursor.x >= margin_left) ? margin_left : 0;
                scroll_text_row(buffer, state, erase_style(buffer, state));
                cursor.x = wrap_x;
                cursor.y = static_cast<std::int32_t>(state.scroll_bottom());
            }
            else
            {
                cursor = buffer.cursor_position();
            }
            if (consumed != 0)
            {
                state.previous_character = text[consumed - 1];
                state.has_previous_character = true;
            }
        }
        auto compute_line_limit = [&]() -> std::int32_t {
            return (cursor.y >= margin_top && cursor.y <= margin_bottom && cursor.x <= margin_right)
                       ? margin_right + 1
                       : static_cast<std::int32_t>(width);
        };
        auto current_line_limit = compute_line_limit();
        while (consumed < text_size)
        {
            const auto cluster = *screen::grapheme_range<Mode, Ambiguous>{text.substr(consumed)}.begin();
            assert(!cluster.text.empty());

            auto columns = line_drawing ? 1 : cluster.width;
            if (columns <= 0)
            {
                columns = 1;
            }
            assert(columns <= 2);
            if (cursor.x + static_cast<std::int32_t>(columns) > current_line_limit)
            {
                const auto previous_y = cursor.y;
                buffer.add_flags(static_cast<std::size_t>(cursor.y), screen::line_flag::wrap);
                cursor.x =
                    (cursor.y >= margin_top && cursor.y <= margin_bottom && cursor.x >= margin_left) ? margin_left : 0;
                ++cursor.y;
                if (previous_y == margin_bottom && cursor.x >= margin_left && cursor.x <= margin_right)
                {
                    scroll_text_row(buffer, state, erase_style(buffer, state));
                    cursor.y = margin_bottom;
                }
                if (static_cast<std::size_t>(cursor.y) < height)
                {
                    buffer.add_flags(static_cast<std::size_t>(cursor.y), screen::line_flag::wrapped);
                }
                current_line_limit = compute_line_limit();
            }
            if (static_cast<std::size_t>(cursor.y) >= height)
            {
                cursor.y = static_cast<std::int32_t>(height) - 1;
                current_line_limit = compute_line_limit();
            }
            if (state.insert_mode)
            {
                buffer.insert_text_columns(static_cast<std::size_t>(cursor.x), static_cast<std::size_t>(cursor.y),
                                           static_cast<std::size_t>(columns),
                                           static_cast<std::size_t>(current_line_limit));
            }
            const std::u16string_view cluster_text{cluster.text.data(), cluster.text.size()};
            const bool wrote = cluster.has_primary()
                                   ? buffer.write_glyph(cursor, cluster.primary(), columns, style, hyperlink, flags)
                                   : buffer.write_glyph(cursor, cluster_text, columns, style, hyperlink, flags);
            if (!wrote)
            {
                break;
            }
            state.previous_character = last_codepoint(cluster_text);
            state.has_previous_character = true;
            cursor.x += static_cast<std::int32_t>(columns);
            consumed += cluster.text.size();
        }
        buffer.set_cursor_position(static_cast<std::size_t>(cursor.x), static_cast<std::size_t>(cursor.y));
        last_consumed_ = consumed;
    }

    void apply_resize_window(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                             console::console_state &state)
    {
        const auto rows = message.payload.resize.rows;
        const auto cols = message.payload.resize.cols;
        if (rows <= 0 || cols <= 0)
        {
            return;
        }
        const auto width = static_cast<std::size_t>(cols);
        const auto height = static_cast<std::size_t>(rows);
        const auto old_height = buffer.height();
        const auto old_position = buffer.cursor_position();
        state.resize(interop::to_column_count(width), interop::to_row_count(height));
        buffer.resize(interop::to_cell_extent(width, height), state.default_style);
        buffer.set_viewport(interop::cell_rect{0, 0, interop::to_column_count(width), interop::to_row_count(height)});
        // resize 把光标夹进新范围后，再按高度差把光标整体平移，保持它相对底部的行距。
        const auto y = height > old_height ? old_position.y + (height - old_height)
                       : static_cast<std::size_t>(old_position.y) > old_height - height
                           ? static_cast<std::size_t>(old_position.y) - (old_height - height)
                           : 0;
        buffer.set_cursor_position(old_position.x, y);
    }

    void apply_alternate_buffer(bool enabled, screen::screen_buffer &buffer, console::console_state &state)
    {
        if (enabled)
        {
            state.save_alt_cursor(buffer);
            buffer.set_alternate(true);
        }
        else
        {
            buffer.set_alternate(false);
            (void)state.restore_alt_cursor(buffer);
        }
    }

    void apply_alternate_buffer_without_cursor(bool enabled, bool clear_on_exit, screen::screen_buffer &buffer)
    {
        if (enabled)
        {
            buffer.set_alternate(true, false);
        }
        else
        {
            buffer.set_alternate(false, clear_on_exit);
        }
    }

    void apply_cpr(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                   console::console_state &state) noexcept
    {
        buffer.set_cursor_position(static_cast<std::size_t>(std::max<int>(message.payload.cpr.col - 1, 0)),
                                   static_cast<std::size_t>(std::max<int>(message.payload.cpr.row - 1, 0)));
    }

    // Mirrors conhost's _CursorMovePosition: absolute coordinates use the
    // origin-mode margin origin, and margin clamping only applies when the
    // original cursor was already inside the corresponding margin.
    void move_cursor(screen::screen_buffer &buffer, const console::console_state &state,
                     detail::cursor_axis_offset row_offset, detail::cursor_axis_offset col_offset,
                     bool clamp_in_margins) noexcept
    {
        const auto page_width = static_cast<int>(buffer.width());
        const auto page_height = static_cast<int>(buffer.height());
        const auto top = static_cast<int>(state.scroll_top());
        const auto bottom = static_cast<int>(state.scroll_bottom());
        const auto left = static_cast<int>(state.scroll_left());
        const auto right = static_cast<int>(state.scroll_right());
        const bool origin = state.private_mode_enabled(console::private_mode::origin);

        const auto original_x = static_cast<int>(buffer.cursor_x());
        const auto original_y = static_cast<int>(buffer.cursor_y());
        auto row = original_y;
        auto col = original_x;

        if (row_offset.kind == detail::cursor_axis_kind::absolute)
        {
            row = origin ? top : 0;
        }
        if (col_offset.kind == detail::cursor_axis_kind::absolute)
        {
            col = origin ? left : 0;
        }
        row += row_offset.value;
        col += col_offset.value;
        row = std::clamp(row, 0, page_height - 1);
        col = std::clamp(col, 0, page_width - 1);

        if (clamp_in_margins || origin)
        {
            if (original_x >= left && original_x <= right)
            {
                if (original_y >= top)
                {
                    row = std::max(row, top);
                }
                if (original_y <= bottom)
                {
                    row = std::min(row, bottom);
                }
            }
            if (row >= top && row <= bottom)
            {
                if (original_x >= left)
                {
                    col = std::max(col, left);
                }
                if (original_x <= right)
                {
                    col = std::min(col, right);
                }
            }
        }
        buffer.set_cursor_position(static_cast<std::size_t>(col), static_cast<std::size_t>(row));
    }

    void apply_cursor_horizontal_absolute(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                                          console::console_state &state) noexcept
    {
        move_cursor(buffer, state, detail::cursor_relative(0),
                    detail::cursor_absolute(std::max<int>(message.payload.position.col - 1, 0)), false);
    }

    void apply_cursor_vertical_absolute(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                                        console::console_state &state) noexcept
    {
        move_cursor(buffer, state, detail::cursor_absolute(std::max<int>(message.payload.position.row - 1, 0)),
                    detail::cursor_relative(0), false);
    }

    void apply_cursor_relative(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                               console::console_state &state) noexcept
    {
        const auto &cursor = message.payload.cursor_relative;
        const auto count = std::max<int>(cursor.count, 1);
        move_cursor(buffer, state, detail::cursor_relative(static_cast<int>(cursor.row_delta * count)),
                    detail::cursor_relative(static_cast<int>(cursor.col_delta * count)), true);
    }

    void apply_cursor_line_relative(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                                    console::console_state &state, std::ptrdiff_t dy) noexcept
    {
        const auto count = std::max<int>(message.payload.count.value, 1);
        move_cursor(buffer, state, detail::cursor_relative(static_cast<int>(dy * count)), detail::cursor_absolute(0),
                    true);
    }

    void apply_tab_stop(vtparser::vt_tab_stop_action action, screen::screen_buffer &buffer,
                        console::console_state &state) noexcept
    {
        switch (action)
        {
        case vtparser::vt_tab_stop_action::set:
            state.tabs().set(buffer.cursor_x(), true);
            break;
        case vtparser::vt_tab_stop_action::clear_current:
            state.tabs().set(buffer.cursor_x(), false);
            break;
        case vtparser::vt_tab_stop_action::clear_all:
            state.tabs().clear();
            break;
        }
    }

    void apply_index(screen::screen_buffer &buffer, console::console_state &state)
    {
        const auto x = buffer.cursor_x();
        const auto y = buffer.cursor_y();
        const auto bottom = state.scroll_bottom();
        if (y != bottom || !state.in_horizontal_margins(x))
        {
            if (y + 1 < buffer.height())
            {
                buffer.set_cursor_position(x, y + 1);
            }
            return;
        }
        scroll_margin_up(buffer, state, erase_style(buffer, state));
    }

    void apply_reverse_index(screen::screen_buffer &buffer, console::console_state &state)
    {
        const auto x = buffer.cursor_x();
        const auto y = buffer.cursor_y();
        const auto top = state.scroll_top();
        const auto bottom = state.scroll_bottom();
        if (y == top && state.in_horizontal_margins(x))
        {
            const auto left = static_cast<std::size_t>(state.scroll_left());
            const auto right = static_cast<std::size_t>(state.scroll_right());
            buffer.scroll_region_down(interop::make_cell_rect(left, top, right - left + 1, bottom - top + 1), 1,
                                      erase_style(buffer, state));
        }
        else if (y != 0)
        {
            buffer.set_cursor_position(x, y - 1);
        }
    }

    void apply_column_mode(bool enabled, screen::screen_buffer &buffer, console::console_state &state)
    {
        if (!state.private_mode_enabled(console::private_mode::allow_deccolm))
        {
            return;
        }

        const auto width = enabled ? std::size_t{132} : std::size_t{80};
        state.set_private_mode(console::private_mode::column_mode, enabled);
        state.resize(interop::to_column_count(width), buffer.height());
        buffer.resize(interop::cell_extent{interop::to_column_count(width), buffer.height()}, state.default_style);
        state.set_private_mode(console::private_mode::origin, false);
        state.set_private_mode(console::private_mode::allow_declrmm, false);
        state.reset_scroll_region(buffer.height());
        buffer.set_cursor_position(std::size_t{0}, std::size_t{0});
        buffer.clear();
    }

    void apply_origin_mode(bool enabled, screen::screen_buffer &buffer, console::console_state &state)
    {
        state.set_private_mode(console::private_mode::origin, enabled);
        buffer.set_cursor_position(enabled ? std::size_t{state.scroll_left()} : std::size_t{0},
                                   enabled ? std::size_t{state.scroll_top()} : std::size_t{0});
    }

    void apply_private_mode(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                            console::console_state &state)
    {
        const auto &payload = message.payload.private_mode;
        if (payload.query)
        {
            return;
        }

        for (const auto number : payload.modes)
        {
            const auto mode = console::private_mode_from_number(static_cast<std::uint16_t>(number));
            if (mode == console::private_mode::invalid)
            {
                // conhost 不支持的模式：本地不产生效果；ConPTY 的原样转发由
                // 输出路径负责，不能在这里重新实现本地语义。
                continue;
            }

            switch (mode)
            {
            case console::private_mode::column_mode:
                apply_column_mode(payload.enabled, buffer, state);
                break;
            case console::private_mode::origin:
                apply_origin_mode(payload.enabled, buffer, state);
                break;
            case console::private_mode::allow_declrmm:
                (void)state.set_private_mode(mode, payload.enabled);
                state.reset_horizontal_margins(buffer.width());
                if (payload.enabled)
                {
                    reset_line_rendition_range(buffer, 0, buffer.height() - 1);
                }
                break;
            case console::private_mode::alternate_screen_no_save:
                apply_alternate_buffer_without_cursor(payload.enabled, false, buffer);
                break;
            case console::private_mode::alternate_screen_clear:
                apply_alternate_buffer_without_cursor(payload.enabled, true, buffer);
                break;
            case console::private_mode::save_cursor:
                if (payload.enabled)
                {
                    apply_save_cursor(buffer, state);
                }
                else
                {
                    apply_restore_cursor(buffer, state);
                }
                break;
            case console::private_mode::alternate_screen:
                apply_alternate_buffer(payload.enabled, buffer, state);
                break;
            case console::private_mode::text_measurement:
                // 永久状态，由会话文本测量配置决定；设置/复位不改变行为。
                break;
            default:
                (void)state.set_private_mode(mode, payload.enabled);
                break;
            }
        }
    }

    void apply_window_title(const vtparser::vt_message &message, console::console_state &state)
    {
        state.title.clear();
        state.title.assign(message.payload.title);
        state.output.title_changed = true;
    }

    void apply_window_visibility(bool visible, console::console_state &state) noexcept
    {
        state.window_visible = visible;
        state.output.window_visibility_changed = true;
    }

    void apply_cursor_shape(const vtparser::vt_message &message, console::console_state &state) noexcept
    {
        const auto shape = message.payload.cursor_shape;
        if (shape == 0)
        {
            // DECSCUSR 0 restores the terminal profile's default cursor. Keep
            // that as a distinct state so we emit "0 q" instead of forcing a
            // blinking block (which looks wide and uses the profile cursor color).
            state.cursor().default_shape = true;
            state.cursor().blinking = true;
            return;
        }

        state.cursor().default_shape = false;
        switch (shape)
        {
        case 3:
        case 4:
            state.cursor().style = config::cursor_style::underline;
            break;
        case 5:
        case 6:
            state.cursor().style = config::cursor_style::beam;
            break;
        default:
            state.cursor().style = config::cursor_style::block;
            break;
        }
        // DECSCUSR: 1/3/5 blink, 2/4/6 steady.
        state.cursor().blinking = shape == 1 || shape == 3 || shape == 5;
    }

    // DECSTR（CSI ! p）：软复位。复原终端语义状态，但不动屏幕内容、历史、
    // 光标位置与制表位（这些属于 RIS 的职责）。
    void apply_soft_reset(screen::screen_buffer &buffer, console::console_state &state) noexcept
    {
        // SGR 回到默认。
        state.default_style = screen::default_cell_style;
        state.default_attributes = 0x07;

        // 模式：插入关、原点关、自动换行开、光标键正常、光标可见、
        // 光标形状回到终端 profile 的默认值、数字键盘。其余 DECSTR 不改变
        // 的模式由目录中的 reset_on_decstr 决定，不在载体里另列一份。
        state.insert_mode = false;
        state.reset_charsets();
        state.reset_kitty_keyboard();
        state.character_protected = false;
        state.has_previous_character = false;
        state.reset_private_modes(false);
        state.cursor().default_shape = true;

        state.reset_scroll_region(buffer.height());
        state.reset_horizontal_margins(buffer.width());
        reset_line_rendition_range(buffer, 0, buffer.height() - 1);
    }

    // RIS（ESC c）：硬复位到初始状态。清屏并释放滚动历史、光标归位、退出备用屏、
    // 复位私有模式/SGR/制表位/滚动区域/字符集。与 DECSTR 的区别是它也动内容、
    // 光标位置与制表位。
    void apply_hard_reset(screen::screen_buffer &buffer, console::console_state &state)
    {
        if (buffer.alternate_active())
        {
            apply_alternate_buffer(false, buffer, state);
            state.output.alternate_changed = true;
        }

        buffer.clear();
        buffer.clear_history();
        state.output.scrollback_cleared = true;
        buffer.set_cursor_position(std::size_t{0}, std::size_t{0});

        const bool was_132_columns = state.private_mode_enabled(console::private_mode::column_mode);
        // 按目录恢复 RIS 默认项；1049/2027 由屏幕或会话配置持有，不在这里写位。
        state.reset_private_modes(true);

        state.default_style = screen::default_cell_style;
        state.default_attributes = 0x07;
        state.default_hyperlink = {};
        if (was_132_columns)
        {
            state.resize(interop::to_column_count(80), buffer.height());
            buffer.resize(interop::cell_extent{interop::to_column_count(80), buffer.height()}, state.default_style);
            buffer.set_cursor_position(std::size_t{0}, std::size_t{0});
        }
        state.insert_mode = false;
        state.reset_charsets();
        state.reset_kitty_keyboard();
        state.character_protected = false;
        state.has_previous_character = false;
        state.reset_scroll_region(buffer.height());
        state.reset_horizontal_margins(buffer.width());
        reset_line_rendition_range(buffer, 0, buffer.height() - 1);
        state.reset_tab_stops(buffer.width());

        state.cursor().default_shape = true;
        state.output.viewport_changed = true;
    }

    void apply_save_cursor(screen::screen_buffer &buffer, console::console_state &state) noexcept
    {
        state.save_cursor(buffer);
    }

    void apply_restore_cursor(screen::screen_buffer &buffer, console::console_state &state) noexcept
    {
        (void)state.restore_cursor(buffer);
    }

    void apply_palette_color(const vtparser::vt_message &message, console::console_state &state)
    {
        const auto &color = message.payload.color;
        if (color.index < 0 || color.index >= 16)
        {
            return;
        }
        state.set_terminal_palette_entry(static_cast<std::size_t>(color.index),
                                         (static_cast<std::uint32_t>(color.color.value) << 16) |
                                             (static_cast<std::uint32_t>(color.color.g) << 8) | color.color.b);
    }

    void apply_left_right_margin(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                                 console::console_state &state)
    {
        if (!state.private_mode_enabled(console::private_mode::allow_declrmm))
        {
            // Mode 69 off: CSI s is the ANSI.SYS cursor save operation.
            apply_save_cursor(buffer, state);
            return;
        }

        const auto page_width = static_cast<int>(buffer.width());
        auto left = static_cast<int>(message.payload.horizontal_margin.left);
        auto right = static_cast<int>(message.payload.horizontal_margin.right);
        if (left <= 0)
        {
            left = 1;
        }
        if (right <= 0)
        {
            right = page_width;
        }
        if (left >= right || right > page_width)
        {
            return;
        }
        if (left == 1 && right == page_width)
        {
            state.reset_horizontal_margins(buffer.width());
        }
        else
        {
            state.set_horizontal_margins(interop::to_column_count(left - 1), interop::to_column_count(right - 1));
        }
        move_cursor(buffer, state, detail::cursor_absolute(0), detail::cursor_absolute(0), false);
    }

    void apply_scroll_region(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                             console::console_state &state)
    {
        const auto top =
            interop::to_row_count(static_cast<std::size_t>(std::max<int>(message.payload.scroll_region.top - 1, 0)));
        const auto bottom = message.payload.scroll_region.bottom == 0
                                ? static_cast<interop::row_count>(buffer.height() - 1)
                                : interop::to_row_count(static_cast<std::size_t>(
                                      std::max<int>(message.payload.scroll_region.bottom - 1, 0)));
        state.set_scroll_region(top, std::min(bottom, static_cast<interop::row_count>(buffer.height() - 1)),
                                buffer.height());
        // DECSTBM homes the cursor to the margin origin in origin mode, or to
        // the absolute page origin otherwise.
        move_cursor(buffer, state, detail::cursor_absolute(0), detail::cursor_absolute(0), false);
    }

    void apply_scroll(const vtparser::vt_message &message, screen::screen_buffer &buffer, console::console_state &state)
    {
        const auto &scroll = message.payload.scroll;
        const auto count = static_cast<std::size_t>(std::max<int>(scroll.count, 1));
        const auto top = state.scroll_top();
        const auto bottom = state.scroll_bottom();
        const auto left = static_cast<std::size_t>(state.scroll_left());
        const auto right = static_cast<std::size_t>(state.scroll_right());
        const interop::cell_rect area = interop::make_cell_rect(left, top, right - left + 1, bottom - top + 1);
        const auto fill_style = erase_style(buffer, state);
        if (scroll.up)
        {
            buffer.scroll_region_up(area, count, fill_style);
        }
        else
        {
            buffer.scroll_region_down(area, count, fill_style);
        }
    }

    void apply_erase_characters(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                                console::console_state &state)
    {
        const auto count = static_cast<std::size_t>(std::max<int>(message.payload.count.value, 0));
        const auto x = buffer.cursor_x();
        if (count == 0 || x >= buffer.width())
        {
            return;
        }
        buffer.fill_rect(interop::make_cell_rect(x, buffer.cursor_y(), std::min(count, buffer.width() - x), 1),
                         erase_cell(buffer, state));
    }

    void apply_insert_lines(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                            console::console_state &state)
    {
        const auto count = static_cast<std::size_t>(std::max<int>(message.payload.count.value, 0));
        const auto y = buffer.cursor_y();
        const auto x = buffer.cursor_x();
        if (count == 0 || y < state.scroll_top() || y > state.scroll_bottom() || !state.in_horizontal_margins(x))
        {
            return;
        }
        const auto left = static_cast<std::size_t>(state.scroll_left());
        const auto right = static_cast<std::size_t>(state.scroll_right());
        buffer.scroll_region_down(interop::make_cell_rect(left, y, right - left + 1, state.scroll_bottom() - y + 1),
                                  count, erase_style(buffer, state));
        buffer.set_cursor_position(left, y);
    }

    void apply_delete_lines(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                            console::console_state &state)
    {
        const auto count = static_cast<std::size_t>(std::max<int>(message.payload.count.value, 0));
        const auto y = buffer.cursor_y();
        const auto x = buffer.cursor_x();
        if (count == 0 || y < state.scroll_top() || y > state.scroll_bottom() || !state.in_horizontal_margins(x))
        {
            return;
        }
        const auto left = static_cast<std::size_t>(state.scroll_left());
        const auto right = static_cast<std::size_t>(state.scroll_right());
        buffer.scroll_region_up(interop::make_cell_rect(left, y, right - left + 1, state.scroll_bottom() - y + 1),
                                count, erase_style(buffer, state));
        buffer.set_cursor_position(left, y);
    }

    void apply_insert_characters(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                                 console::console_state &state)
    {
        const auto count = static_cast<std::size_t>(std::max<int>(message.payload.count.value, 0));
        const auto x = static_cast<std::size_t>(buffer.cursor_x());
        const auto y = static_cast<std::size_t>(buffer.cursor_y());
        const auto width = static_cast<std::size_t>(buffer.width());
        if (count == 0 || x >= width)
        {
            return;
        }
        const bool in_vertical_margins =
            buffer.cursor_y() >= state.scroll_top() && buffer.cursor_y() <= state.scroll_bottom();
        const auto area_left = in_vertical_margins ? static_cast<std::size_t>(state.scroll_left()) : std::size_t{0};
        const auto area_right = in_vertical_margins ? static_cast<std::size_t>(state.scroll_right()) : width - 1;
        if (x < area_left || x > area_right)
        {
            return;
        }
        const auto remaining = area_right - x + 1;
        const auto shift = std::min(count, remaining);
        const auto copy_width = remaining - shift;
        if (copy_width != 0)
        {
            buffer.copy_rect(interop::make_cell_rect(x, y, copy_width, 1), interop::cell_rect{}, false,
                             screen::coord{static_cast<std::int32_t>(x + shift), static_cast<std::int32_t>(y)});
        }
        buffer.fill_rect(interop::make_cell_rect(x, y, shift, 1), erase_cell(buffer, state));
    }

    void apply_delete_characters(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                                 console::console_state &state)
    {
        const auto count = static_cast<std::size_t>(std::max<int>(message.payload.count.value, 0));
        const auto x = static_cast<std::size_t>(buffer.cursor_x());
        const auto y = static_cast<std::size_t>(buffer.cursor_y());
        const auto width = static_cast<std::size_t>(buffer.width());
        if (count == 0 || x >= width)
        {
            return;
        }
        const bool in_vertical_margins =
            buffer.cursor_y() >= state.scroll_top() && buffer.cursor_y() <= state.scroll_bottom();
        const auto area_left = in_vertical_margins ? static_cast<std::size_t>(state.scroll_left()) : std::size_t{0};
        const auto area_right = in_vertical_margins ? static_cast<std::size_t>(state.scroll_right()) : width - 1;
        if (x < area_left || x > area_right)
        {
            return;
        }
        const auto remaining = area_right - x + 1;
        const auto removed = std::min(count, remaining);
        const auto copy_width = remaining - removed;
        if (copy_width != 0)
        {
            buffer.copy_rect(interop::make_cell_rect(x + removed, y, copy_width, 1), interop::cell_rect{}, false,
                             screen::coord{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)});
        }
        buffer.fill_rect(interop::make_cell_rect(area_right + 1 - removed, y, removed, 1), erase_cell(buffer, state));
    }

    void apply_insert_columns(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                              console::console_state &state)
    {
        const auto count = static_cast<std::size_t>(std::max<int>(message.payload.count.value, 0));
        const auto x = static_cast<std::size_t>(buffer.cursor_x());
        const auto y = static_cast<std::size_t>(buffer.cursor_y());
        const auto top = static_cast<std::size_t>(state.scroll_top());
        const auto bottom = static_cast<std::size_t>(state.scroll_bottom());
        const auto left = static_cast<std::size_t>(state.scroll_left());
        const auto right = static_cast<std::size_t>(state.scroll_right());
        if (count == 0 || y < top || y > bottom || x < left || x > right)
        {
            return;
        }
        const auto remaining = right - x + 1;
        const auto shift = std::min(count, remaining);
        const auto copy_width = remaining - shift;
        if (copy_width != 0)
        {
            buffer.copy_rect(interop::make_cell_rect(x, top, copy_width, bottom - top + 1), interop::cell_rect{}, false,
                             screen::coord{static_cast<std::int32_t>(x + shift), static_cast<std::int32_t>(top)});
        }
        buffer.fill_rect(interop::make_cell_rect(x, top, shift, bottom - top + 1), erase_cell(buffer, state));
    }

    void apply_delete_columns(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                              console::console_state &state)
    {
        const auto count = static_cast<std::size_t>(std::max<int>(message.payload.count.value, 0));
        const auto x = static_cast<std::size_t>(buffer.cursor_x());
        const auto y = static_cast<std::size_t>(buffer.cursor_y());
        const auto top = static_cast<std::size_t>(state.scroll_top());
        const auto bottom = static_cast<std::size_t>(state.scroll_bottom());
        const auto left = static_cast<std::size_t>(state.scroll_left());
        const auto right = static_cast<std::size_t>(state.scroll_right());
        if (count == 0 || y < top || y > bottom || x < left || x > right)
        {
            return;
        }
        const auto remaining = right - x + 1;
        const auto removed = std::min(count, remaining);
        const auto copy_width = remaining - removed;
        if (copy_width != 0)
        {
            buffer.copy_rect(interop::make_cell_rect(x + removed, top, copy_width, bottom - top + 1),
                             interop::cell_rect{}, false,
                             screen::coord{static_cast<std::int32_t>(x), static_cast<std::int32_t>(top)});
        }
        buffer.fill_rect(interop::make_cell_rect(right + 1 - removed, top, removed, bottom - top + 1),
                         erase_cell(buffer, state));
    }

    void apply_sgr(const vtparser::vt_message &message, screen::screen_buffer &buffer, console::console_state &state)
    {
        const auto &payload = message.payload.sgr;
        const auto base_style = state.default_style;
        const auto base_attributes = state.default_attributes;
        const auto *style_table = &buffer.styles();
        // 只记住紧邻的上一条 SGR：真实负载里重复的是连续的同一条序列
        // （连续同色文本），交替发不同颜色时本来就没有可复用的结果。
        if (sgr_cache_.valid && sgr_cache_.style_table == style_table && sgr_cache_.payload == payload &&
            sgr_cache_.base_style == base_style && sgr_cache_.base_attributes == base_attributes)
        {
            state.default_style = sgr_cache_.result_style;
            state.default_attributes = sgr_cache_.result_attributes;
            return;
        }

        auto style = buffer.styles().at(base_style);
        if (payload.has(vtparser::vt_sgr_flag::reset))
        {
            style = screen::text_style{};
            state.default_attributes = 0x07;
        }

        // 只遍历本条 SGR 真正改变的属性位，而不是逐个属性做 has/clears 两次
        // 判断。真实负载绝大多数 SGR 只改一个属性，这条路径从 ~18 次位测试
        // 降到一次 countr_zero + 一次查表。
        struct sgr_attribute_mapping
        {
            screen::text_style_attribute attribute;
            std::uint16_t legacy_bit;
        };
        static constexpr std::array<sgr_attribute_mapping, 10> attribute_mappings{{
            {},
            {screen::text_style_attribute::bold, 0x0008},
            {screen::text_style_attribute::faint, 0},
            {screen::text_style_attribute::italic, 0},
            {screen::text_style_attribute::underline, 0x8000},
            {screen::text_style_attribute::blink, 0},
            {screen::text_style_attribute::negative, 0x4000},
            {screen::text_style_attribute::conceal, 0},
            {screen::text_style_attribute::strikethrough, 0},
            {screen::text_style_attribute::overline, 0},
        }};

        auto changed_flags = static_cast<std::uint16_t>(payload.set_flags | payload.clear_flags);
        changed_flags &= static_cast<std::uint16_t>(~vtparser::vt_sgr_flag_bit(vtparser::vt_sgr_flag::reset));
        while (changed_flags != 0)
        {
            const auto index = std::countr_zero(changed_flags);
            const auto bit = static_cast<std::uint16_t>(1u << index);
            changed_flags = static_cast<std::uint16_t>(changed_flags & ~bit);

            const auto enabled = (payload.set_flags & bit) != 0;
            const auto &mapping = attribute_mappings[index];
            detail::set_style_attribute(style, mapping.attribute, enabled);
            if (mapping.legacy_bit != 0)
            {
                state.default_attributes =
                    enabled ? static_cast<std::uint16_t>(state.default_attributes | mapping.legacy_bit)
                            : static_cast<std::uint16_t>(state.default_attributes & ~mapping.legacy_bit);
            }
        }
        if (payload.has(vtparser::vt_sgr_flag::underline) || payload.clears(vtparser::vt_sgr_flag::underline))
        {
            switch (payload.underline_style)
            {
            case vtparser::vt_underline_style::single:
                style.underline_style = screen::underline_style::single;
                break;
            case vtparser::vt_underline_style::double_underline:
                style.underline_style = screen::underline_style::double_underline;
                break;
            case vtparser::vt_underline_style::curl:
                style.underline_style = screen::underline_style::curl;
                break;
            case vtparser::vt_underline_style::dotted:
                style.underline_style = screen::underline_style::dotted;
                break;
            case vtparser::vt_underline_style::dashed:
                style.underline_style = screen::underline_style::dashed;
                break;
            case vtparser::vt_underline_style::none:
                style.underline_style = screen::underline_style::none;
                break;
            case vtparser::vt_underline_style::unspecified:
                style.underline_style = screen::underline_style::default_style;
                break;
            }
        }
        if (payload.fg.kind != vtparser::vt_sgr_color_kind::none)
        {
            if (payload.fg.is_default())
            {
                style.foreground = screen::color{};
                state.default_attributes = static_cast<std::uint16_t>((state.default_attributes & 0xFFF0) | 0x07);
            }
            else if (payload.fg.is_indexed())
            {
                LOG2("sgr indexed fg=%u", static_cast<unsigned>(payload.fg.value));
                style.foreground = screen::color{screen::color_kind::indexed, payload.fg.value};
                state.default_attributes =
                    static_cast<std::uint16_t>((state.default_attributes & 0xFFF0) | ansi_to_bgri(payload.fg.value));
            }
            else
            {
                style.foreground = screen::color{screen::color_kind::rgb,
                                                 (static_cast<std::uint32_t>(payload.fg.value) << 16) |
                                                     (static_cast<std::uint32_t>(payload.fg.g) << 8) | payload.fg.b};
            }
        }
        if (payload.bg.kind != vtparser::vt_sgr_color_kind::none)
        {
            if (payload.bg.is_default())
            {
                style.background = screen::color{};
            }
            else if (payload.bg.is_indexed())
            {
                style.background = screen::color{screen::color_kind::indexed, payload.bg.value};
                state.default_attributes = static_cast<std::uint16_t>((state.default_attributes & 0xFF0F) |
                                                                      (ansi_to_bgri(payload.bg.value) << 4));
            }
            else
            {
                style.background = screen::color{screen::color_kind::rgb,
                                                 (static_cast<std::uint32_t>(payload.bg.value) << 16) |
                                                     (static_cast<std::uint32_t>(payload.bg.g) << 8) | payload.bg.b};
            }
        }
        if (payload.underline.kind != vtparser::vt_sgr_color_kind::none)
        {
            if (payload.underline.is_default())
            {
                style.underline = screen::color{};
            }
            else if (payload.underline.is_indexed())
            {
                style.underline = screen::color{screen::color_kind::indexed, payload.underline.value};
            }
            else
            {
                style.underline =
                    screen::color{screen::color_kind::rgb, (static_cast<std::uint32_t>(payload.underline.value) << 16) |
                                                               (static_cast<std::uint32_t>(payload.underline.g) << 8) |
                                                               payload.underline.b};
            }
        }
        style.legacy_attributes = state.default_attributes;
        state.default_style = buffer.styles().intern(style);
        sgr_cache_ = sgr_cache_entry{
            payload, style_table, base_style, base_attributes, state.default_style, state.default_attributes, true};
    }

    static std::uint16_t ansi_to_bgri(std::uint8_t index) noexcept
    {
        const auto low = static_cast<std::uint16_t>(index & 0x0F);
        return static_cast<std::uint16_t>((low & 0x01 ? 0x04 : 0) | (low & 0x02 ? 0x02 : 0) | (low & 0x04 ? 0x01 : 0) |
                                          (low & 0x08 ? 0x08 : 0));
    }

    void apply_semantic_prompt(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                               const console::console_state &state)
    {
        const auto y = static_cast<std::size_t>(buffer.cursor_y());
        if (message.payload.semantic.kind == u'A')
        {
            buffer.add_flags(y, screen::line_flag::prompt_end);
            return;
        }
        if (message.payload.semantic.kind == u'B')
        {
            buffer.add_flags(y, screen::line_flag::command_start);
            return;
        }
        if (message.payload.semantic.kind == u'C')
        {
            buffer.add_flags(y, screen::line_flag::command_executed);
            return;
        }
        if (message.payload.semantic.kind != u'D')
        {
            return;
        }

        buffer.add_flags(y, screen::line_flag::command_end);
        std::int32_t exit_code = 0;
        for (const char16_t ch : message.payload.semantic.argument)
        {
            if (ch < u'0' || ch > u'9')
            {
                break;
            }
            exit_code = exit_code * 10 + static_cast<std::int32_t>(ch - u'0');
        }
        buffer.set_command_exit_code(y, exit_code);
    }

    static void erase_rect(screen::screen_buffer &buffer, interop::cell_rect area, const screen::cell &blank,
                           bool selective) noexcept
    {
        if (selective)
        {
            buffer.fill_rect_unprotected(area, blank);
        }
        else
        {
            buffer.fill_rect(area, blank);
        }
    }

    void apply_erase_in_display(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                                console::console_state &state)
    {
        const auto x = buffer.cursor_x();
        const auto y = buffer.cursor_y();
        const auto width = buffer.width();
        const auto height = buffer.height();
        const auto blank = erase_cell(buffer, state);
        const auto selective = message.payload.erase.selective;
        switch (message.payload.erase.mode)
        {
        case 0:
            erase_rect(buffer, interop::make_cell_rect(x, y, width - x, 1), blank, selective);
            if (y + 1 < height)
            {
                erase_rect(buffer, interop::make_cell_rect(0, y + 1, width, height - y - 1), blank, selective);
            }
            break;
        case 1:
            if (y != 0)
            {
                erase_rect(buffer, interop::make_cell_rect(0, 0, width, y), blank, selective);
            }
            erase_rect(buffer, interop::make_cell_rect(0, y, x + 1, 1), blank, selective);
            break;
        case 2:
            erase_rect(buffer, interop::make_cell_rect(0, 0, width, height), blank, selective);
            break;
        case 3:
            // ED 3 = 清屏并丢弃滚动历史（xterm 扩展）。历史在 clear_history
            // 里真正释放；scrollback_cleared 让输出侧通知宿主终端清掉它自己的
            // 历史（ConPTY 下历史在宿主那边翻页）。
            erase_rect(buffer, interop::make_cell_rect(0, 0, width, height), blank, selective);
            buffer.clear_history();
            state.output.scrollback_cleared = true;
            break;
        default:
            break;
        }
    }

    void apply_erase_in_line(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                             const console::console_state &state)
    {
        const auto x = buffer.cursor_x();
        const auto y = buffer.cursor_y();
        const auto width = buffer.width();
        std::size_t first = 0;
        std::size_t count = width;
        switch (message.payload.erase.mode)
        {
        case 0:
            first = x;
            count = width - x;
            break;
        case 1:
            count = x + 1;
            break;
        case 2:
            break;
        default:
            return;
        }
        erase_rect(buffer, interop::make_cell_rect(first, y, count, 1), erase_cell(buffer, state),
                   message.payload.erase.selective);
    }

    void apply_hyperlink(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                         console::console_state &state)
    {
        if (message.payload.hyperlink.uri.empty())
        {
            state.default_hyperlink = screen::no_cell_hyperlink;
            return;
        }

        uri_.assign(message.payload.hyperlink.uri);
        id_.assign(message.payload.hyperlink.id);
        LOG2("apply_hyperlink intern uri=%zu id=%zu", uri_.size(), id_.size());
        state.default_hyperlink = buffer.hyperlinks().intern(uri_, id_);
        LOG2("apply_hyperlink done");
    }

    void apply_line_feed(screen::screen_buffer &buffer, console::console_state &state)
    {
        apply_line_feed_impl(buffer, state, state.line_feed_new_line());
    }

    void apply_next_line(screen::screen_buffer &buffer, console::console_state &state)
    {
        apply_line_feed_impl(buffer, state, true);
    }

    void apply_line_feed_impl(screen::screen_buffer &buffer, console::console_state &state, bool with_return)
    {
        if (!with_return)
        {
            apply_index(buffer, state);
            return;
        }
        const auto x = buffer.cursor_x();
        const auto y = buffer.cursor_y();
        const auto top = state.scroll_top();
        const auto bottom = state.scroll_bottom();
        const auto clamp_to_margin = y >= top && y <= bottom && x >= state.scroll_left();
        const auto new_x = clamp_to_margin ? state.scroll_left() : interop::column_count{0};

        if (y != bottom || !state.in_horizontal_margins(new_x))
        {
            if (y + 1 < buffer.height())
            {
                buffer.set_cursor_position(new_x, y + 1);
            }
            else
            {
                buffer.set_cursor_position(new_x, y);
            }
            return;
        }

        scroll_margin_up(buffer, state, erase_style(buffer, state));
        buffer.set_cursor_position(new_x, bottom);
    }

    void apply_cursor_position(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                               console::console_state &state)
    {
        const auto &position = message.payload.position;
        if (position.row == 0)
        {
            apply_cursor_horizontal_absolute(message, buffer, state);
            return;
        }
        if (position.col == 0)
        {
            apply_cursor_vertical_absolute(message, buffer, state);
            return;
        }
        move_cursor(buffer, state, detail::cursor_absolute(std::max<int>(position.row - 1, 0)),
                    detail::cursor_absolute(std::max<int>(position.col - 1, 0)), false);
    }

    void reset_line_rendition_range(screen::screen_buffer &buffer, std::size_t top, std::size_t bottom) noexcept
    {
        constexpr auto rendition_mask =
            static_cast<screen::line_flags>(screen::line_flag_ops::raw(screen::line_flag::double_width) |
                                            screen::line_flag_ops::raw(screen::line_flag::double_height_top) |
                                            screen::line_flag_ops::raw(screen::line_flag::double_height_bottom));
        for (auto y = top; y <= bottom; ++y)
        {
            buffer.set_flags(y, static_cast<screen::line_flags>(buffer.flags(y) & ~rendition_mask));
        }
    }

    void apply_line_rendition(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                              const console::console_state &state)
    {
        const auto y = static_cast<std::size_t>(buffer.cursor_y());
        auto flags = buffer.flags(y);
        constexpr auto rendition_mask =
            static_cast<screen::line_flags>(screen::line_flag_ops::raw(screen::line_flag::double_width) |
                                            screen::line_flag_ops::raw(screen::line_flag::double_height_top) |
                                            screen::line_flag_ops::raw(screen::line_flag::double_height_bottom));
        flags &= ~rendition_mask;

        switch (message.payload.line_rendition)
        {
        case 3:
            flags |= screen::line_flag_ops::raw(screen::line_flag::double_height_top);
            break;
        case 4:
            flags |= screen::line_flag_ops::raw(screen::line_flag::double_height_bottom);
            break;
        case 6:
            flags |= screen::line_flag_ops::raw(screen::line_flag::double_width);
            break;
        case 5:
        default:
            break;
        }
        buffer.set_flags(y, flags);
    }

    // DECALN (ESC # 8): fill the active page with E using standard erase
    // attributes, clear line rendition, reset margins/origin, and home the
    // cursor.
    void apply_screen_alignment_pattern(screen::screen_buffer &buffer, console::console_state &state)
    {
        const auto fill_style = erase_style(buffer, state);
        const auto fill_attributes = buffer.styles().at(fill_style).legacy_attributes;
        buffer.clear(fill_style);
        buffer.fill_chars(interop::make_cell_rect(0, 0, buffer.width(), buffer.height()), u'E');
        reset_line_rendition_range(buffer, 0, buffer.height() - 1);
        state.default_style = fill_style;
        state.default_attributes = fill_attributes;
        state.set_private_mode(console::private_mode::origin, false);
        state.set_private_mode(console::private_mode::allow_declrmm, false);
        state.reset_scroll_region(buffer.height());
        state.reset_horizontal_margins(buffer.width());
        buffer.set_cursor_position(0, 0);
    }

    [[nodiscard]] std::size_t last_consumed() const noexcept
    {
        return last_consumed_;
    }

  private:
    // DECECM (mode 117): when reset, erases keep only the current foreground
    // and background colors and clear SGR modifiers and hyperlinks; when set,
    // erases use the default text attributes and colors.
    [[nodiscard]] static screen::cell_style erase_style(screen::screen_buffer &buffer,
                                                        const console::console_state &state) noexcept
    {
        if (state.private_mode_enabled(console::private_mode::erase_color))
        {
            return buffer.styles().intern(screen::text_style{.legacy_attributes = 0x0007});
        }
        auto style = buffer.styles().at(state.default_style);
        style.attributes = 0;
        style.underline = {};
        style.legacy_attributes = static_cast<std::uint16_t>(state.default_attributes & 0x00FF);
        return buffer.styles().intern(style);
    }

    [[nodiscard]] static screen::cell erase_cell(screen::screen_buffer &buffer,
                                                 const console::console_state &state) noexcept
    {
        return screen::cell::blank(erase_style(buffer, state), screen::no_cell_hyperlink);
    }

    static void scroll_margin_up(screen::screen_buffer &buffer, const console::console_state &state,
                                 screen::cell_style style) noexcept
    {
        const auto top = state.scroll_top();
        const auto bottom = state.scroll_bottom();
        const auto left = static_cast<std::size_t>(state.scroll_left());
        const auto right = static_cast<std::size_t>(state.scroll_right());
        if (top == 0 && static_cast<std::size_t>(bottom) + 1 == buffer.height() && left == 0 &&
            right + 1 == buffer.width())
        {
            buffer.scroll_up(1, style);
        }
        else
        {
            buffer.scroll_region_up(
                interop::make_cell_rect(left, top, right - left + 1, static_cast<std::size_t>(bottom) - top + 1), 1,
                style);
        }
    }

    utility::raw_u16string text_;
    utility::raw_u16string uri_;
    utility::raw_u16string id_;

    // 上一条 SGR 的解析结果。SGR 是增量语义，命中条件必须包含 base_style。
    struct sgr_cache_entry
    {
        vtparser::vt_sgr_payload payload;
        const screen::style_table *style_table{};
        screen::cell_style base_style{};
        std::uint16_t base_attributes{};
        screen::cell_style result_style{};
        std::uint16_t result_attributes{};
        bool valid{};
    };

    sgr_cache_entry sgr_cache_{};
    std::size_t last_consumed_{};
};

} // namespace corehost::vtstate

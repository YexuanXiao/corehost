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

    void apply_charset(bool line_drawing, console::console_state &state) noexcept
    {
        state.line_drawing_charset = line_drawing;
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
                (buffer.cursor_x() >= buffer.width() || buffer.cursor_y() > state.scroll_bottom()))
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
                if (start_x >= buffer.width() || start_y > bottom)
                {
                    return false;
                }
                columns = std::min(columns, buffer.width() - start_x);
                if (rows > 0 && start_y + rows > bottom + 1)
                {
                    const auto margin_height = bottom - top + 1;
                    const auto scroll = std::min(rows - (bottom + 1 - start_y), margin_height);
                    if (scroll != 0)
                    {
                        buffer.scroll_region_up(
                            interop::make_cell_rect(0, interop::to_row_count(top), buffer.width(),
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
        LOG2("image wrote x=%zu y=%zu cols=%zu rows=%zu image_table=%zu sixel=%d", start_x, start_y, columns,
             rows, buffer.images().size(), sixel_image ? 1 : 0);
        if (move_cursor)
        {
            buffer.set_cursor_position(cursor_x, cursor_y);
        }
        return true;
    }
    void apply_text(const vtparser::vt_message &message, screen::screen_buffer &buffer, console::console_state &state,
                    vtparser::vt_message_id id = vtparser::vt_message_id::continue_text)
    {
        if (state.ambiguous_is_wide)
        {
            switch (state.measurement)
            {
            case config::text_measurement::console:
                apply_text_impl<config::text_measurement::console, true>(message, buffer, state, id);
                break;
            case config::text_measurement::wcswidth:
                apply_text_impl<config::text_measurement::wcswidth, true>(message, buffer, state, id);
                break;
            default:
                apply_text_impl<config::text_measurement::graphemes, true>(message, buffer, state, id);
                break;
            }
        }
        else
        {
            switch (state.measurement)
            {
            case config::text_measurement::console:
                apply_text_impl<config::text_measurement::console, false>(message, buffer, state, id);
                break;
            case config::text_measurement::wcswidth:
                apply_text_impl<config::text_measurement::wcswidth, false>(message, buffer, state, id);
                break;
            default:
                apply_text_impl<config::text_measurement::graphemes, false>(message, buffer, state, id);
                break;
            }
        }
    }

  public:
    void scroll_text_row(screen::screen_buffer &buffer, console::console_state &state,
                         screen::cell_style style) noexcept
    {
        const auto top = state.scroll_top();
        const auto bottom = state.scroll_bottom();
        if (top == 0 && bottom + 1 == buffer.height())
        {
            buffer.scroll_up(1, style);
        }
        else
        {
            buffer.scroll_region_up(interop::make_cell_rect(0, top, buffer.width(), bottom - top + 1), 1, style);
        }
    }

    template <config::text_measurement Mode, bool Ambiguous>
    void apply_text_impl(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                         console::console_state &state, vtparser::vt_message_id id)
    {
        auto text = message.payload.text;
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
        const bool line_drawing = state.line_drawing_charset;
        assert(cursor.x >= 0 && cursor.y >= 0);

        std::size_t consumed = 0;
        // A text_ascii block is the scanner's pure ASCII run. It can use the
        // row fast path only when the DEC graphics charset did not translate
        // the run into non-ASCII line-drawing codepoints first.
        assert(!text.empty());
        if (id == vtparser::vt_message_id::text_ascii && !line_drawing)
        {
            const auto run = buffer.write_text_row_ascii(text, style, true, hyperlink);
            consumed = run.consumed;
            if (run.needs_scroll)
            {
                scroll_text_row(buffer, state, erase_style(buffer, state));
                cursor.x = 0;
                cursor.y = static_cast<std::int32_t>(state.scroll_bottom());
            }
            else
            {
                cursor = buffer.cursor_position();
            }
        }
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
            if (static_cast<std::size_t>(cursor.x) + static_cast<std::size_t>(columns) > width)
            {
                buffer.add_flags(static_cast<std::size_t>(cursor.y), screen::line_flag::wrap);
                cursor.x = 0;
                ++cursor.y;
                if (static_cast<std::size_t>(cursor.y) < height)
                {
                    buffer.add_flags(static_cast<std::size_t>(cursor.y), screen::line_flag::wrapped);
                }
            }
            if (static_cast<std::size_t>(cursor.y) >= height)
            {
                scroll_text_row(buffer, state, erase_style(buffer, state));
                cursor.y = static_cast<std::int32_t>(state.scroll_bottom());
            }
            if (!buffer.write_glyph(cursor, std::u16string_view{cluster.text.data(), cluster.text.size()}, columns,
                                    style, hyperlink))
            {
                break;
            }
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

    void apply_cpr(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                   console::console_state &state) noexcept
    {
        buffer.set_cursor_position(static_cast<std::size_t>(std::max<int>(message.payload.cpr.col - 1, 0)),
                                   static_cast<std::size_t>(std::max<int>(message.payload.cpr.row - 1, 0)));
    }

    void apply_cursor_horizontal_absolute(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                                          console::console_state &state) noexcept
    {
        buffer.set_cursor_position(static_cast<std::size_t>(std::max<int>(message.payload.position.col - 1, 0)),
                                   buffer.cursor_y());
    }

    void apply_cursor_vertical_absolute(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                                        console::console_state &state) noexcept
    {
        buffer.set_cursor_position(buffer.cursor_x(),
                                   static_cast<std::size_t>(std::max<int>(message.payload.position.row - 1, 0)));
    }

    void apply_cursor_relative(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                               console::console_state &state, std::ptrdiff_t dx, std::ptrdiff_t dy) noexcept
    {
        const auto count = std::max<int>(message.payload.count.value, 1);
        const auto x = static_cast<std::ptrdiff_t>(buffer.cursor_x()) + dx * count;
        const auto y = static_cast<std::ptrdiff_t>(buffer.cursor_y()) + dy * count;
        buffer.set_cursor_position(static_cast<std::size_t>(std::max<std::ptrdiff_t>(x, 0)),
                                   static_cast<std::size_t>(std::max<std::ptrdiff_t>(y, 0)));
    }

    void apply_tab_stop(int operation, screen::screen_buffer &buffer, console::console_state &state) noexcept
    {
        switch (operation)
        {
        case 0:
            state.tabs().set(buffer.cursor_x(), true);
            break;
        case 1:
            state.tabs().set(buffer.cursor_x(), false);
            break;
        default:
            state.tabs().clear();
            break;
        }
    }

    void apply_index(screen::screen_buffer &buffer, console::console_state &state)
    {
        const auto x = buffer.cursor_x();
        const auto y = buffer.cursor_y();
        const auto top = state.scroll_top();
        const auto bottom = state.scroll_bottom();

        if (y < bottom)
        {
            buffer.set_cursor_position(x, y + 1);
            return;
        }
        if (y > bottom)
        {
            if (y + 1 < buffer.height())
            {
                buffer.set_cursor_position(x, y + 1);
            }
            else
            {
                buffer.scroll_up(1, erase_style(buffer, state));
                buffer.set_cursor_position(x, buffer.height() - 1);
            }
            return;
        }

        if (top == 0 && bottom + 1 == buffer.height())
        {
            buffer.scroll_up(1, erase_style(buffer, state));
        }
        else
        {
            buffer.scroll_region_up(interop::make_cell_rect(0, top, buffer.width(), bottom - top + 1), 1,
                                    erase_style(buffer, state));
        }
        buffer.set_cursor_position(x, bottom);
    }

    void apply_reverse_index(screen::screen_buffer &buffer, console::console_state &state)
    {
        const auto top = state.scroll_top();
        const auto bottom = state.scroll_bottom();
        if (buffer.cursor_y() == top)
        {
            buffer.scroll_region_down(interop::make_cell_rect(0, top, buffer.width(), bottom - top + 1), 1,
                                      erase_style(buffer, state));
        }
        else
        {
            buffer.set_cursor_position(buffer.cursor_x(), buffer.cursor_y() - 1);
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
        buffer.set_cursor_position(std::size_t{0}, enabled ? std::size_t{state.scroll_top()} : std::size_t{0});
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
        state.line_drawing_charset = false;
        state.reset_private_modes(false);
        state.cursor().default_shape = true;

        state.reset_scroll_region(buffer.height());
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
        state.line_drawing_charset = false;
        state.reset_scroll_region(buffer.height());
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
        const auto index = message.payload.palette.index;
        if (index < 0 || index >= 16)
        {
            return;
        }
        state.color_table[static_cast<std::size_t>(index)] =
            (static_cast<std::uint32_t>(message.payload.palette.r) << 16) |
            (static_cast<std::uint32_t>(message.payload.palette.g) << 8) | message.payload.palette.b;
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
    }

    void apply_scroll(const vtparser::vt_message &message, screen::screen_buffer &buffer, console::console_state &state,
                      bool up)
    {
        const auto count = static_cast<std::size_t>(std::max<int>(message.payload.count.value, 1));
        const auto top = state.scroll_top();
        const auto bottom = state.scroll_bottom();
        const interop::cell_rect area = interop::make_cell_rect(0, top, buffer.width(), bottom - top + 1);
        const auto fill_style = erase_style(buffer, state);
        if (up)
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
        const auto bottom = state.scroll_bottom();
        if (count == 0 || y >= bottom)
        {
            return;
        }
        const auto fill_style = erase_style(buffer, state);
        buffer.scroll_region_down(interop::make_cell_rect(0, y, buffer.width(), bottom - y + 1), count, fill_style);
    }

    void apply_delete_lines(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                            console::console_state &state)
    {
        const auto count = static_cast<std::size_t>(std::max<int>(message.payload.count.value, 0));
        const auto y = buffer.cursor_y();
        const auto bottom = state.scroll_bottom();
        if (count == 0 || y >= bottom)
        {
            return;
        }
        const auto fill_style = erase_style(buffer, state);
        buffer.scroll_region_up(interop::make_cell_rect(0, y, buffer.width(), bottom - y + 1), count, fill_style);
    }

    void apply_insert_characters(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                                 console::console_state &state)
    {
        const auto count = static_cast<std::size_t>(std::max<int>(message.payload.count.value, 0));
        const auto x = buffer.cursor_x();
        const auto y = buffer.cursor_y();
        const auto width = buffer.width();
        if (count == 0 || x >= width)
        {
            return;
        }
        buffer.copy_rect(interop::make_cell_rect(x, y, width - x, 1), interop::cell_rect{}, false,
                         screen::coord{static_cast<std::int32_t>(x + count), static_cast<std::int32_t>(y)});
        buffer.fill_rect(interop::make_cell_rect(x, y, std::min(count, width - x), 1), erase_cell(buffer, state));
    }

    void apply_delete_characters(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                                 console::console_state &state)
    {
        const auto count = static_cast<std::size_t>(std::max<int>(message.payload.count.value, 0));
        const auto x = buffer.cursor_x();
        const auto y = buffer.cursor_y();
        const auto width = buffer.width();
        if (count == 0 || x >= width)
        {
            return;
        }
        const auto removed = std::min(count, width - x);
        buffer.copy_rect(interop::make_cell_rect(x + removed, y, width - x - removed, 1), interop::cell_rect{}, false,
                         screen::coord{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)});
        buffer.fill_rect(interop::make_cell_rect(width - removed, y, removed, 1), erase_cell(buffer, state));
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
        static constexpr std::array<sgr_attribute_mapping, 9> attribute_mappings{{
            {},
            {screen::text_style_attribute::bold, 0x0008},
            {screen::text_style_attribute::faint, 0},
            {screen::text_style_attribute::italic, 0},
            {screen::text_style_attribute::underline, 0x8000},
            {screen::text_style_attribute::blink, 0},
            {screen::text_style_attribute::negative, 0x4000},
            {screen::text_style_attribute::conceal, 0},
            {screen::text_style_attribute::strikethrough, 0},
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

    void apply_erase_in_display(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                                console::console_state &state)
    {
        const auto x = buffer.cursor_x();
        const auto y = buffer.cursor_y();
        const auto width = buffer.width();
        const auto height = buffer.height();
        const auto blank = erase_cell(buffer, state);
        switch (message.payload.erase_mode)
        {
        case 0:
            buffer.fill_rect(interop::make_cell_rect(x, y, width - x, 1), blank);
            if (y + 1 < height)
            {
                buffer.fill_rect(interop::make_cell_rect(0, y + 1, width, height - y - 1), blank);
            }
            break;
        case 1:
            if (y != 0)
            {
                buffer.fill_rect(interop::make_cell_rect(0, 0, width, y), blank);
            }
            buffer.fill_rect(interop::make_cell_rect(0, y, x + 1, 1), blank);
            break;
        case 2:
            buffer.fill_rect(interop::make_cell_rect(0, 0, width, height), blank);
            break;
        case 3:
            // ED 3 = 清屏并丢弃滚动历史（xterm 扩展）。历史在 clear_history
            // 里真正释放；scrollback_cleared 让输出侧通知宿主终端清掉它自己的
            // 历史（ConPTY 下历史在宿主那边翻页）。
            buffer.fill_rect(interop::make_cell_rect(0, 0, width, height), blank);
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
        switch (message.payload.erase_mode)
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
        buffer.fill_rect(interop::make_cell_rect(first, y, count, 1), erase_cell(buffer, state));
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
        const auto y = buffer.cursor_y();
        const auto top = state.scroll_top();
        const auto bottom = state.scroll_bottom();

        if (y < bottom)
        {
            buffer.set_cursor_position(0, y + 1);
            return;
        }
        if (y > bottom)
        {
            if (y + 1 < buffer.height())
            {
                buffer.set_cursor_position(0, y + 1);
            }
            else
            {
                buffer.scroll_up(1, erase_style(buffer, state));
                buffer.set_cursor_position(0, buffer.height() - 1);
            }
            return;
        }

        if (top == 0 && bottom + 1 == buffer.height())
        {
            buffer.scroll_up(1, erase_style(buffer, state));
        }
        else
        {
            buffer.scroll_region_up(interop::make_cell_rect(0, top, buffer.width(), bottom - top + 1), 1,
                                    erase_style(buffer, state));
        }
        buffer.set_cursor_position(0, bottom);
    }

    void apply_next_line(screen::screen_buffer &buffer, console::console_state &state)
    {
        buffer.set_cursor_position(0, buffer.cursor_y());
        apply_line_feed(buffer, state);
    }

    void apply_cursor_position(const vtparser::vt_message &message, screen::screen_buffer &buffer,
                               console::console_state &state)
    {
        const auto row = static_cast<std::size_t>(std::max<int>(message.payload.position.row - 1, 0));
        const auto column = static_cast<std::size_t>(std::max<int>(message.payload.position.col - 1, 0));
        buffer.set_cursor_position(column, row);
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

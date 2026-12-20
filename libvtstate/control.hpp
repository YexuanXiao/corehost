#pragma once

#include "buffer.hpp"
#include "utility/numeric.hpp"
#include "text.hpp"
#include "libconfig/config.hpp"
#include "libconsolestate/private_mode.hpp"

#include <cstdint>
#include <string_view>

namespace corehost::vtserializer
{

inline void append_hyperlink_open(byte_buffer &output, std::u8string_view params, std::u8string_view uri)
{
    output.append_text(u8"\x1b]8;");
    output.append_text(params);
    output.append_text(u8";");
    output.append_text(uri);
    output.push_back(static_cast<char8_t>(0x07));
}

inline void append_hyperlink_close(byte_buffer &output)
{
    output.append_text(u8"\x1b]8;;");
    output.push_back(static_cast<char8_t>(0x07));
}

inline void append_line_rendition(byte_buffer &output, unsigned value)
{
    const char8_t sequence[3]{
        static_cast<char8_t>(0x1B),
        u8'#',
        static_cast<char8_t>(u8'0' + value),
    };
    output.append(std::span<const char8_t>{sequence, 3});
}

inline void append_cup(byte_buffer &output, unsigned row, unsigned column)
{
    char sequence[32];
    auto *first = sequence;
    *first++ = static_cast<char>(0x1B);
    *first++ = '[';
    first = utility::write_integer(first, sequence + sizeof(sequence), row + 1);
    *first++ = ';';
    first = utility::write_integer(first, sequence + sizeof(sequence), column + 1);
    *first++ = 'H';
    output.append(std::span<const char8_t>{reinterpret_cast<const char8_t *>(sequence),
                                           static_cast<std::size_t>(first - sequence)});
}

inline void append_scroll_up(byte_buffer &output, unsigned lines)
{
    if (lines == 0)
        return;
    char sequence[24];
    auto *first = sequence;
    *first++ = static_cast<char>(0x1B);
    *first++ = '[';
    first = utility::write_integer(first, sequence + sizeof(sequence), lines);
    *first++ = 'S';
    output.append(std::span<const char8_t>{reinterpret_cast<const char8_t *>(sequence),
                                           static_cast<std::size_t>(first - sequence)});
}

inline void append_hyperlink_open_id(byte_buffer &output, std::u16string_view id, std::u16string_view uri)
{
    output.append_text(u8"\x1b]8;id=");
    append_utf16(output, id);
    output.append_text(u8";");
    append_utf16(output, uri);
    output.push_back(static_cast<char8_t>(0x07));
}

inline void append_cursor_visibility(byte_buffer &output, bool visible)
{
    output.append_text(visible ? u8"\x1b[?25h" : u8"\x1b[?25l");
}

inline void append_cursor_shape(byte_buffer &output, corehost::config::cursor_style style, bool blinking,
                                bool is_default = false)
{
    if (is_default)
    {
        output.append_text(u8"\x1b[0 q");
        return;
    }
    // DECSCUSR 只区分 block/underline/bar 三种形状；形状索引 * 2 + (1 闪 / 2 稳)
    // 就是 DECSCUSR 编码。形状解析统一走 config::resolve_cursor_shape()，
    // 这里只做"三类形状 → DECSCUSR 索引"的映射。
    unsigned shape = 2;
    switch (corehost::config::resolve_cursor_shape(style, corehost::config::cursor_shape::beam))
    {
    case corehost::config::cursor_shape::block:
        shape = 0;
        break;
    case corehost::config::cursor_shape::underline:
        shape = 1;
        break;
    case corehost::config::cursor_shape::beam:
    default:
        shape = 2;
        break;
    }
    const unsigned code = shape * 2 + (blinking ? 1u : 2u);
    char sequence[8];
    auto *first = sequence;
    *first++ = static_cast<char>(0x1B);
    *first++ = '[';
    first = utility::write_integer(first, sequence + sizeof(sequence), code);
    *first++ = ' ';
    *first++ = 'q';
    output.append(std::span<const char8_t>{reinterpret_cast<const char8_t *>(sequence),
                                           static_cast<std::size_t>(first - sequence)});
}

inline void append_private_mode(byte_buffer &output, unsigned mode, bool enabled)
{
    output.append_text(u8"\x1b[?");
    output.append_number(static_cast<int>(mode));
    output.append_text(enabled ? u8"h" : u8"l");
}

inline void append_private_mode(byte_buffer &output, console::private_mode mode, bool enabled)
{
    append_private_mode(output, console::private_mode_number(mode), enabled);
}

// Conhost couples the console API mouse-input switch to both VT mouse tracking
// and SGR encoding in one sequence.
inline void append_mouse_input_mode(byte_buffer &output, bool enabled)
{
    output.append_text(u8"\x1b[?");
    output.append_number(console::private_mode_number(console::private_mode::mouse_tracking_any));
    output.append_text(u8";");
    output.append_number(console::private_mode_number(console::private_mode::mouse_encoding_sgr));
    output.append_text(enabled ? u8"h" : u8"l");
}

inline void append_erase_line(byte_buffer &output, int mode = 0)
{
    output.append_text(u8"\x1b[");
    output.append_number(mode);
    output.append_text(u8"K");
}

inline void append_erase_display(byte_buffer &output, int mode = 0)
{
    output.append_text(u8"\x1b[");
    output.append_number(mode);
    output.append_text(u8"J");
}

inline void append_clear_screen(byte_buffer &output)
{
    output.append_text(u8"\x1b[2J");
}

inline void append_window_title(byte_buffer &output, std::u16string_view title)
{
    // 标题来自控制台应用：C0 控制字符（尤其 BEL/ESC）会提前终止 OSC 或注入
    // 转义序列，这里一律过滤。DEL 同属不可见控制字符。
    output.append_text(u8"\x1b]0;");
    for (const auto ch : title)
    {
        if (ch >= 0x20 && ch != 0x7F)
        {
            append_utf16_unit(output, ch);
        }
    }
    output.push_back(static_cast<char8_t>(0x07));
}
template <typename String>
inline void append_mouse_sgr(String &output, int button, int x, int y, bool release)
{
    output.append(u"\x1b[<");
    utility::append_integer(output, button);
    output.push_back(u';');
    utility::append_integer(output, x + 1);
    output.push_back(u';');
    utility::append_integer(output, y + 1);
    output.push_back(release ? u'm' : u'M');
}
template <typename String>
inline void append_cursor_position_response(String &output, unsigned row, unsigned column)
{
    output.append(u"\x1b[");
    utility::append_integer(output, row + 1);
    output.push_back(u';');
    utility::append_integer(output, column + 1);
    output.push_back(u'R');
}

template <typename String>
inline void append_device_attributes_response(String &output)
{
    output.append(u"\x1b[?1;2c");
}

template <typename String>
inline void append_vt52_device_attributes_response(String &output)
{
    output.append(u"\x1b/Z");
}

template <typename String>
inline void append_private_mode_response(String &output, unsigned mode, unsigned status)
{
    output.append(u"\x1b[?");
    utility::append_integer(output, static_cast<int>(mode));
    output.push_back(u';');
    utility::append_integer(output, static_cast<int>(status));
    output.append(u"$y");
}
inline void append_request_cursor_position(byte_buffer &output)
{
    output.append_text(u8"\x1b[6n");
}

inline void append_window_visibility(byte_buffer &output, bool visible)
{
    output.append_text(visible ? u8"\x1b[1t" : u8"\x1b[2t");
}

} // namespace corehost::vtserializer

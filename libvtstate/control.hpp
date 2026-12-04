#pragma once

#include "buffer.hpp"
#include "text.hpp"
#include "config.hpp"

#include <charconv>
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
    auto result = std::to_chars(first, sequence + sizeof(sequence), row + 1);
    first = result.ptr;
    *first++ = ';';
    result = std::to_chars(first, sequence + sizeof(sequence), column + 1);
    first = result.ptr;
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
    const auto result = std::to_chars(first, sequence + sizeof(sequence), lines);
    first = result.ptr;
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
    auto result = std::to_chars(first, sequence + sizeof(sequence), code);
    first = result.ptr;
    *first++ = ' ';
    *first++ = 'q';
    output.append(std::span<const char8_t>{reinterpret_cast<const char8_t *>(sequence),
                                           static_cast<std::size_t>(first - sequence)});
}

inline void append_private_mode(byte_buffer &output, int mode, bool enabled)
{
    output.append_text(u8"\x1b[?");
    output.append_number(mode);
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
    output.append_text(u8"\x1b]0;");
    append_utf16(output, title);
    output.push_back(static_cast<char8_t>(0x07));
}
template <typename String>
inline void append_mouse_sgr(String &output, int button, int x, int y, bool release)
{
    output.append(u"\x1b[<");
    char digits[64]{};
    auto *first = digits;
    auto result = std::to_chars(first, digits + sizeof(digits), button);
    for (auto *digit = digits; digit != result.ptr; ++digit)
    {
        output.push_back(static_cast<char16_t>(*digit));
    }
    output.push_back(u';');
    result = std::to_chars(digits, digits + sizeof(digits), x + 1);
    for (auto *digit = digits; digit != result.ptr; ++digit)
    {
        output.push_back(static_cast<char16_t>(*digit));
    }
    output.push_back(u';');
    result = std::to_chars(digits, digits + sizeof(digits), y + 1);
    for (auto *digit = digits; digit != result.ptr; ++digit)
    {
        output.push_back(static_cast<char16_t>(*digit));
    }
    output.push_back(release ? u'm' : u'M');
}
template <typename String>
inline void append_cursor_position_response(String &output, unsigned row, unsigned column)
{
    char digits[32]{};
    output.append(u"\x1b[");
    auto result = std::to_chars(digits, digits + sizeof(digits), row + 1);
    for (auto *digit = digits; digit != result.ptr; ++digit)
    {
        output.push_back(static_cast<char16_t>(*digit));
    }
    output.push_back(u';');
    result = std::to_chars(digits, digits + sizeof(digits), column + 1);
    for (auto *digit = digits; digit != result.ptr; ++digit)
    {
        output.push_back(static_cast<char16_t>(*digit));
    }
    output.push_back(u'R');
}

template <typename String>
inline void append_device_attributes_response(String &output)
{
    output.append(u"\x1b[?1;2c");
}
inline void append_request_cursor_position(byte_buffer &output)
{
    output.append_text(u8"\x1b[6n");
}

} // namespace corehost::vtserializer

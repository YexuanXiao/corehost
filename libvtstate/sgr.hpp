#pragma once

#include "buffer.hpp"
#include "utility/numeric.hpp"

#include "libscreen/style.hpp"

#include <array>
#include <cstdint>

namespace corehost::vtserializer
{

inline char *append_color(char *first, char *last, const screen::color &value, unsigned base_code) noexcept
{
    if (value.kind == screen::color_kind::rgb)
    {
        *first++ = ';';
        first = utility::write_integer(first, last, base_code);
        *first++ = ';';
        *first++ = '2';
        for (unsigned shift = 16; shift != 0; shift -= 8)
        {
            *first++ = ';';
            first = utility::write_integer(first, last, (value.value >> shift) & 0xFFu);
        }
        *first++ = ';';
        return utility::write_integer(first, last, value.value & 0xFFu);
    }
    if (value.kind == screen::color_kind::indexed)
    {
        *first++ = ';';
        first = utility::write_integer(first, last, base_code);
        *first++ = ';';
        *first++ = '5';
        *first++ = ';';
        return utility::write_integer(first, last, value.value);
    }
    return first;
}

inline void append_sgr_style(byte_buffer &output, const screen::text_style &style)
{
    char sequence[96];
    auto *first = sequence;
    *first++ = static_cast<char>(0x1B);
    *first++ = '[';
    *first++ = '0';

    constexpr std::array<std::pair<std::uint16_t, char>, 8> attribute_codes{{
        {screen::text_style_attribute_bit(screen::text_style_attribute::bold), '1'},
        {screen::text_style_attribute_bit(screen::text_style_attribute::faint), '2'},
        {screen::text_style_attribute_bit(screen::text_style_attribute::italic), '3'},
        {screen::text_style_attribute_bit(screen::text_style_attribute::underline), '4'},
        {screen::text_style_attribute_bit(screen::text_style_attribute::blink), '5'},
        {screen::text_style_attribute_bit(screen::text_style_attribute::negative), '7'},
        {screen::text_style_attribute_bit(screen::text_style_attribute::conceal), '8'},
        {screen::text_style_attribute_bit(screen::text_style_attribute::strikethrough), '9'},
    }};
    for (const auto &[bit, code] : attribute_codes)
    {
        if ((style.attributes & bit) != 0)
        {
            *first++ = ';';
            *first++ = code;
        }
    }

    first = append_color(first, sequence + sizeof(sequence), style.foreground, 38);
    first = append_color(first, sequence + sizeof(sequence), style.background, 48);
    first = append_color(first, sequence + sizeof(sequence), style.underline, 58);

    *first++ = 'm';
    output.append(std::span<const char8_t>{reinterpret_cast<const char8_t *>(sequence),
                                           static_cast<std::size_t>(first - sequence)});
}

} // namespace corehost::vtserializer
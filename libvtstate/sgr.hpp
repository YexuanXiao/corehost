#pragma once

#include "buffer.hpp"
#include "utility/numeric.hpp"

#include "libscreen/style.hpp"

#include <array>
#include <cstdint>

namespace corehost::vtserializer
{

template <typename String, std::size_t N>
inline void append_ascii(String &output, const std::array<typename String::value_type, N> &value) noexcept
{
    output.append_range(value);
}

template <typename String>
inline void append_sgr_color(String &output, const screen::color &value, unsigned base_code) noexcept
{
    using value_type = typename String::value_type;
    if (value.kind == screen::color_kind::rgb)
    {
        output.push_back(static_cast<value_type>(';'));
        utility::append_integer(output, base_code);
        append_ascii(output, std::array<value_type, 3>{';', '2', ';'});
        utility::append_integer(output, (value.value >> 16) & 0xFFu);
        output.push_back(static_cast<value_type>(';'));
        utility::append_integer(output, (value.value >> 8) & 0xFFu);
        output.push_back(static_cast<value_type>(';'));
        utility::append_integer(output, value.value & 0xFFu);
        return;
    }
    if (value.kind == screen::color_kind::indexed)
    {
        output.push_back(static_cast<value_type>(';'));
        utility::append_integer(output, base_code);
        append_ascii(output, std::array<value_type, 3>{';', '5', ';'});
        utility::append_integer(output, value.value);
    }
}

template <typename String>
inline void append_sgr_parameters(String &output, const screen::text_style &style)
{
    using value_type = typename String::value_type;
    output.push_back(static_cast<value_type>('0'));

    constexpr std::array<std::pair<std::uint16_t, char>, 7> attribute_codes{{
        {screen::text_style_attribute_bit(screen::text_style_attribute::bold), '1'},
        {screen::text_style_attribute_bit(screen::text_style_attribute::faint), '2'},
        {screen::text_style_attribute_bit(screen::text_style_attribute::italic), '3'},
        {screen::text_style_attribute_bit(screen::text_style_attribute::blink), '5'},
        {screen::text_style_attribute_bit(screen::text_style_attribute::negative), '7'},
        {screen::text_style_attribute_bit(screen::text_style_attribute::conceal), '8'},
        {screen::text_style_attribute_bit(screen::text_style_attribute::strikethrough), '9'},
    }};
    for (const auto &[bit, code] : attribute_codes)
    {
        if ((style.attributes & bit) != 0)
        {
            append_ascii(output, std::array<value_type, 2>{';', static_cast<value_type>(code)});
        }
    }
    if ((style.attributes & screen::text_style_attribute_bit(screen::text_style_attribute::underline)) != 0)
    {
        if (style.underline_style == screen::underline_style::default_style ||
            style.underline_style == screen::underline_style::single)
        {
            append_ascii(output, std::array<value_type, 2>{';', '4'});
        }
        else
        {
            const auto sub = style.underline_style == screen::underline_style::double_underline ? '2'
                             : style.underline_style == screen::underline_style::curl           ? '3'
                             : style.underline_style == screen::underline_style::dotted         ? '4'
                             : style.underline_style == screen::underline_style::dashed         ? '5'
                                                                                                : '0';
            append_ascii(output, std::array<value_type, 4>{';', '4', ':', static_cast<value_type>(sub)});
        }
    }
    if ((style.attributes & screen::text_style_attribute_bit(screen::text_style_attribute::overline)) != 0)
    {
        append_ascii(output, std::array<value_type, 3>{';', '5', '3'});
    }

    append_sgr_color(output, style.foreground, 38);
    append_sgr_color(output, style.background, 48);
    append_sgr_color(output, style.underline, 58);
    output.push_back(static_cast<value_type>('m'));
}

inline void append_sgr_style(byte_buffer &output, const screen::text_style &style)
{
    output.append_text(u8"\x1b[");
    append_sgr_parameters(output, style);
}

} // namespace corehost::vtserializer
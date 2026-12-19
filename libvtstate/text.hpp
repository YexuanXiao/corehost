#pragma once

#include "buffer.hpp"

#include <libunicode/convert.h>

#include <array>
#include <cassert>
#include <string_view>

namespace corehost::vtserializer
{

namespace detail
{

// 解码器读到高代理项时会无条件读取下一个单元，所以 input 不能以孤立
// 高代理项结尾。所有写 cell 的入口都已通过 next_codepoint 把孤立代理项
// 归一为 U+FFFD，这里只做断言而不是分支。
[[nodiscard]] inline bool ends_with_high_surrogate(std::u16string_view text) noexcept
{
    if (text.empty())
    {
        return false;
    }
    const auto last = static_cast<char16_t>(text.back());
    return last >= 0xD800 && last < 0xDC00;
}

} // namespace detail

inline void append_utf16_unit(byte_buffer &output, char16_t unit)
{
    std::array<char, 4> encoded;
    unicode::decoder<char16_t> decoder;
    unicode::encoder<char> encoder;
    const char16_t *iterator = &unit;
    const auto *last = encoder(decoder(iterator).value_or(0xFFFD), encoded.data());
    output.append(std::span<const char8_t>{reinterpret_cast<const char8_t *>(encoded.data()),
                                           static_cast<std::size_t>(last - encoded.data())});
}

inline void append_utf16(byte_buffer &output, std::u16string_view text)
{
    assert(!detail::ends_with_high_surrogate(text));

    const auto offset = output.size();
    output.resize(offset + utility::narrow_capacity_from_wide(text.size(), true));

    auto *first = reinterpret_cast<char *>(output.mutable_data() + offset);
    auto *last = first;
    unicode::decoder<char16_t> decoder;
    unicode::encoder<char> encoder;
    auto iterator = text.begin();
    while (iterator != text.end())
    {
        last = encoder(decoder(iterator).value_or(0xFFFD), last);
    }

    output.resize(offset + static_cast<std::size_t>(last - first));
}

// Conhost passes application VT through unchanged except that, when
// DISABLE_NEWLINE_AUTO_RETURN is clear, an LF not already preceded by CR gets a
// CR prepended. The previous-character state is kept across parser results
// because CR and LF arrive as separate results from the same output write.
inline void append_utf16_translate_crlf(byte_buffer &output, std::u16string_view text, bool &previous_was_cr)
{
    std::size_t position = 0;
    while (position < text.size())
    {
        auto next = position;
        while (next < text.size() && text[next] != u'\n')
        {
            ++next;
        }
        append_utf16(output, text.substr(position, next - position));
        if (next != position)
        {
            previous_was_cr = text[next - 1] == u'\r';
        }
        position = next;
        if (position == text.size())
        {
            break;
        }
        if (!previous_was_cr)
        {
            append_utf16_unit(output, u'\r');
        }
        auto end = position + 1;
        while (end < text.size() && (text[end] == u'\n' || text[end] == u'\r'))
        {
            ++end;
        }
        append_utf16(output, text.substr(position, end - position));
        previous_was_cr = text[end - 1] == u'\r';
        position = end;
    }
}

} // namespace corehost::vtserializer

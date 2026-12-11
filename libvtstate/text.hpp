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

} // namespace corehost::vtserializer

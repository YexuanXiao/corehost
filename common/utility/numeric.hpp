#pragma once

#include <array>
#include <cassert>
#include <charconv>
#include <concepts>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace corehost::utility
{

// Writes one integer as ASCII digits into [first, last). Returns the number of
// characters written, or 0 when the buffer is too small.
template <std::integral Integer>
[[nodiscard]] std::size_t format_integer(char *first, char *last, Integer value, int base = 10) noexcept
{
    const auto result = std::to_chars(first, last, value, base);
    if (result.ec != std::errc{})
    {
        return 0;
    }
    return static_cast<std::size_t>(result.ptr - first);
}

// Writes one integer and returns the one-past-end pointer. The caller owns a
// buffer large enough for the type; an undersized buffer is an internal bug.
template <std::integral Integer>
char *write_integer(char *first, char *last, Integer value, int base = 10) noexcept
{
    const auto result = std::to_chars(first, last, value, base);
    assert(result.ec == std::errc{});
    return result.ptr;
}

// Appends ASCII digits to any output whose value_type can hold an ASCII byte,
// including std::string, std::u16string, and utility::raw_u16string.
template <typename Output, std::integral Integer>
void append_integer(Output &output, Integer value, int base = 10) noexcept
{
    char buffer[std::numeric_limits<Integer>::digits10 + 3]{};
    const auto length = format_integer(buffer, buffer + sizeof(buffer), value, base);
    for (std::size_t index = 0; index < length; ++index)
    {
        output.push_back(static_cast<typename Output::value_type>(buffer[index]));
    }
}

template <std::integral Integer>
[[nodiscard]] std::u16string to_u16_string(Integer value)
{
    std::u16string text;
    text.reserve(std::numeric_limits<Integer>::digits10 + 3);
    append_integer(text, value);
    return text;
}

template <std::integral Integer>
[[nodiscard]] std::optional<Integer> parse_integer(std::string_view text, int base = 10) noexcept
{
    if (text.empty())
    {
        return std::nullopt;
    }

    Integer value{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value, base);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
    {
        return std::nullopt;
    }
    return value;
}

template <std::floating_point Float>
[[nodiscard]] std::optional<Float> parse_floating(std::string_view text) noexcept
{
    if (text.empty())
    {
        return std::nullopt;
    }

    Float value{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
    {
        return std::nullopt;
    }
    return value;
}
template <std::integral Integer>
[[nodiscard]] std::optional<Integer> parse_integer(std::u16string_view text, int base = 10) noexcept
{
    if (text.empty() || text.size() > 64)
    {
        return std::nullopt;
    }

    std::array<char, 64> narrow{};
    for (std::size_t index = 0; index < text.size(); ++index)
    {
        if (text[index] > 0x7F)
        {
            return std::nullopt;
        }
        narrow[index] = static_cast<char>(text[index]);
    }
    return parse_integer<Integer>(std::string_view{narrow.data(), text.size()}, base);
}

// Parses the longest valid unsigned prefix at position. The position is only
// advanced for accepted digits. Returns nullopt when there are no digits or
// when the value would overflow.
template <std::unsigned_integral Integer>
[[nodiscard]] std::optional<Integer> parse_integer_prefix(
    std::u16string_view text, std::size_t &position, int base = 10,
    std::size_t max_digits = std::numeric_limits<std::size_t>::max()) noexcept
{
    assert(base >= 2 && base <= 36);
    const auto text_size = text.size();
    Integer value = 0;
    std::size_t digits = 0;
    bool overflow = false;

    while (position < text_size && digits < max_digits)
    {
        const auto ch = text[position];
        unsigned digit = 0;
        if (ch >= u'0' && ch <= u'9')
        {
            digit = static_cast<unsigned>(ch - u'0');
        }
        else if (ch >= u'a' && ch <= u'z')
        {
            digit = static_cast<unsigned>(ch - u'a') + 10;
        }
        else if (ch >= u'A' && ch <= u'Z')
        {
            digit = static_cast<unsigned>(ch - u'A') + 10;
        }
        else
        {
            break;
        }
        if (digit >= static_cast<unsigned>(base))
        {
            break;
        }

        if (!overflow)
        {
            const auto max = std::numeric_limits<Integer>::max();
            if (value > (max - static_cast<Integer>(digit)) / static_cast<Integer>(base))
            {
                overflow = true;
            }
            else
            {
                value = static_cast<Integer>(value * static_cast<Integer>(base) + digit);
            }
        }
        ++position;
        ++digits;
    }

    if (digits == 0 || overflow)
    {
        return std::nullopt;
    }
    return value;
}

} // namespace corehost::utility

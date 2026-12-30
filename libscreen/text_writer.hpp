#pragma once

#include <libunicode/convert.h>
#include <libunicode/codepoint_properties.h>
#include <libunicode/grapheme_segmenter.h>
#include <libunicode/width.h>
#include <text_measurement.hpp>

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

namespace corehost::screen
{
[[nodiscard]] constexpr int console_width(char32_t value) noexcept
{
    if (value < 0x20 || value == 0x7F || value == 0x00AD)
    {
        return 0;
    }
    if (value == 0x200B || value == 0x200C || value == 0x200D || value == 0xFEFF)
    {
        return 0;
    }
    if ((value >= 0x0300 && value <= 0x036F) || (value >= 0x1AB0 && value <= 0x1AFF) ||
        (value >= 0x1DC0 && value <= 0x1DFF) || (value >= 0x20D0 && value <= 0x20FF) ||
        (value >= 0xFE20 && value <= 0xFE2F) || (value >= 0xFE00 && value <= 0xFE0F) ||
        (value >= 0xE0100 && value <= 0xE01EF))
    {
        return 0;
    }

    if ((value >= 0x4E00 && value <= 0x9FFF) || (value >= 0x3400 && value <= 0x4DBF) ||
        (value >= 0x20000 && value <= 0x3134F) || (value >= 0xF900 && value <= 0xFAFF) ||
        (value >= 0x2F800 && value <= 0x2FA1F) || (value >= 0xFF01 && value <= 0xFF60) ||
        (value >= 0xFFE0 && value <= 0xFFE6) || (value >= 0x3040 && value <= 0x309F) ||
        (value >= 0x30A0 && value <= 0x30FF) || (value >= 0x31F0 && value <= 0x31FF) ||
        (value >= 0xAC00 && value <= 0xD7AF) || (value >= 0x3130 && value <= 0x318F) ||
        (value >= 0x3000 && value <= 0x303F) || (value >= 0x3200 && value <= 0x33FF) ||
        (value >= 0x2E80 && value <= 0x2FDF) || (value >= 0x31C0 && value <= 0x31EF) ||
        (value >= 0x1F000 && value <= 0x1FFFF) ||
        (value >= 0x2600 && value <= 0x27BF && value != 0x263A && value != 0x263B))
    {
        return 2;
    }

    return 1;
}

[[nodiscard]] inline int unicode_width(char32_t value, bool ambiguous_is_wide) noexcept
{
    if (value < 0x20 || value == 0x7F)
    {
        return 0;
    }
    if (ambiguous_is_wide)
    {
        const auto properties = unicode::codepoint_properties::get(value);
        if (properties.east_asian_width == unicode::East_Asian_Width::Ambiguous)
        {
            return 2;
        }
    }
    return static_cast<int>(unicode::width(value));
}

[[nodiscard]] constexpr int console_codepoint_width(char32_t value) noexcept
{
    return console_width(value);
}

[[nodiscard]] inline int grapheme_codepoint_width(char32_t value, bool ambiguous_is_wide) noexcept
{
    return unicode_width(value, ambiguous_is_wide);
}

[[nodiscard]] inline int wcswidth_codepoint_width(char32_t value, bool ambiguous_is_wide) noexcept
{
    return unicode_width(value, ambiguous_is_wide);
}

// Grapheme cell widths are capped at the widest cell pair the screen buffer can
// represent. Inside that cap, ambiguous-width handling is equivalent to the old
// per-codepoint rule: any ambiguous code point made the cluster two columns.
// If the two-column cap is ever removed, this equivalence must be revisited.
class grapheme_cell_width_accumulator
{
  public:
    void push(char32_t value, bool ambiguous_is_wide) noexcept
    {
        width_.push(value);
        if (ambiguous_is_wide)
        {
            has_ambiguous_ = has_ambiguous_ || unicode::codepoint_properties::get(value).east_asian_width ==
                                                   unicode::East_Asian_Width::Ambiguous;
        }
    }

    void reset() noexcept
    {
        width_.reset();
        has_ambiguous_ = false;
    }

    [[nodiscard]] int width(bool ambiguous_is_wide) const noexcept
    {
        auto result = static_cast<int>(width_.width());
        if (result > 2)
        {
            result = 2;
        }
        if (ambiguous_is_wide && has_ambiguous_)
        {
            result = 2;
        }
        return result;
    }

  private:
    unicode::grapheme_cluster_width_accumulator width_;
    bool has_ambiguous_{};
};

template <config::text_measurement Mode, bool AmbiguousIsWide>
[[nodiscard]] inline int single_codepoint_cluster_width(char32_t value) noexcept
{
    if constexpr (Mode == config::text_measurement::graphemes)
    {
        auto width = static_cast<int>(unicode::width(value));
        if constexpr (AmbiguousIsWide)
        {
            if (unicode::codepoint_properties::get(value).east_asian_width == unicode::East_Asian_Width::Ambiguous)
            {
                width = 2;
            }
        }
        return width > 2 ? 2 : width;
    }
    else
    {
        const auto width = value == 0xFE0F ? 2 : codepoint_width<Mode, AmbiguousIsWide>(value);
        return width > 2 ? 2 : width;
    }
}

template <config::text_measurement Mode, bool AmbiguousIsWide>
class grapheme_cluster_width_state
{
  public:
    void push(char32_t value) noexcept
    {
        if constexpr (Mode == config::text_measurement::graphemes)
        {
            width_.push(value, AmbiguousIsWide);
        }
        else
        {
            width_ += value == 0xFE0F ? 2 : codepoint_width<Mode, AmbiguousIsWide>(value);
        }
    }

    [[nodiscard]] int width() const noexcept
    {
        if constexpr (Mode == config::text_measurement::graphemes)
        {
            return width_.width(AmbiguousIsWide);
        }
        else
        {
            return width_ > 2 ? 2 : width_;
        }
    }

  private:
    std::conditional_t<Mode == config::text_measurement::graphemes, grapheme_cell_width_accumulator, int> width_{};
};

[[nodiscard]] inline int codepoint_width_for(config::text_measurement measurement, char32_t value,
                                             bool ambiguous_is_wide = false) noexcept
{
    switch (measurement)
    {
    case config::text_measurement::console:
        return console_codepoint_width(value);
    case config::text_measurement::graphemes:
        return grapheme_codepoint_width(value, ambiguous_is_wide);
    case config::text_measurement::wcswidth:
        return wcswidth_codepoint_width(value, ambiguous_is_wide);
    }
    return 0;
}

template <config::text_measurement Mode, bool AmbiguousIsWide = false>
[[nodiscard]] inline int codepoint_width(char32_t value) noexcept
{
    return codepoint_width_for(Mode, value, AmbiguousIsWide);
}

template <config::text_measurement Mode, bool AmbiguousIsWide = false>
[[nodiscard]] inline int char_width_for_mode(char32_t value) noexcept
{
    return codepoint_width<Mode, AmbiguousIsWide>(value);
}

struct codepoint_result
{
    char32_t value{};
    std::size_t units{};
};

template <std::input_iterator Iterator, std::sentinel_for<Iterator> Sentinel>
[[nodiscard]] codepoint_result next_codepoint(Iterator &iterator, Sentinel end) noexcept
{
    if (iterator == end)
    {
        return {};
    }

    const auto first = static_cast<std::uint32_t>(*iterator++);
    std::size_t units = 1;
    char16_t buffer[2]{static_cast<char16_t>(first), 0};
    if (first >= 0xD800 && first <= 0xDBFF)
    {
        if (iterator == end)
        {
            return codepoint_result{U'\uFFFD', 1};
        }
        const auto second = static_cast<std::uint32_t>(*iterator);
        if (second < 0xDC00 || second > 0xDFFF)
        {
            return codepoint_result{U'\uFFFD', 1};
        }
        buffer[1] = static_cast<char16_t>(second);
        ++iterator;
        units = 2;
    }
    else if (first >= 0xDC00 && first <= 0xDFFF)
    {
        return codepoint_result{U'\uFFFD', 1};
    }

    auto source = std::begin(buffer);
    const auto decoded = unicode::decoder<char16_t>{}(source);
    if (!decoded.has_value())
    {
        return codepoint_result{U'\uFFFD', units};
    }
    return codepoint_result{decoded.value(), units};
}

[[nodiscard]] inline codepoint_result next_codepoint(std::u16string_view text, std::size_t offset) noexcept
{
    if (offset >= text.size())
    {
        return {};
    }
    auto iterator = text.begin() + static_cast<std::ptrdiff_t>(offset);
    const auto start = iterator;
    const auto decoded = next_codepoint(iterator, text.end());
    return codepoint_result{decoded.value, static_cast<std::size_t>(iterator - start)};
}

struct grapheme_cluster
{
    std::span<const char16_t> text;
    int width{};

    [[nodiscard]] bool has_primary() const noexcept
    {
        return text.size() == 1;
    }

    [[nodiscard]] char16_t primary() const noexcept
    {
        assert(has_primary());
        return text[0];
    }
};

template <config::text_measurement Mode, bool AmbiguousIsWide = false>
class grapheme_iterator
{
  public:
    using iterator_concept = std::forward_iterator_tag;
    using iterator_category = std::forward_iterator_tag;
    using value_type = grapheme_cluster;
    using difference_type = std::ptrdiff_t;
    using reference = value_type;
    using pointer = void;

    grapheme_iterator() noexcept = default;

    explicit grapheme_iterator(std::u16string_view text) noexcept : text_{text}
    {
    }

    [[nodiscard]] value_type operator*() const noexcept
    {
        return scan(offset_);
    }

    grapheme_iterator &operator++() noexcept
    {
        offset_ += scan(offset_).text.size();
        return *this;
    }

    grapheme_iterator operator++(int) noexcept
    {
        auto copy = *this;
        ++*this;
        return copy;
    }

    friend bool operator==(const grapheme_iterator &iterator, std::default_sentinel_t) noexcept
    {
        return iterator.offset_ >= iterator.text_.size();
    }

  private:
    [[nodiscard]] grapheme_cluster finish_scan(std::size_t start, std::size_t end, int width) const noexcept
    {
        return grapheme_cluster{std::span<const char16_t>{text_.data() + start, end - start}, width};
    }

    [[nodiscard]] grapheme_cluster scan(std::size_t start) const noexcept
    {
        if (start >= text_.size())
        {
            return {};
        }

        auto cursor = start;
        const auto first = next_codepoint(text_, cursor);
        const auto text_size = text_.size();
        cursor += first.units;

        // GCB=Other 的码点不会和另一个 GCB=Other/非扩展象形文字的码点组合。
        // 这是绝大多数正文（拉丁、CJK、标点、空格）的形态，直接判定为单码点
        // cluster，跳过 grapheme state machine；组合符/emoji/ZWJ 仍走通用路径。
        const auto first_properties = unicode::codepoint_properties::get(first.value);
        if (first_properties.grapheme_cluster_break == unicode::Grapheme_Cluster_Break::Other &&
            !first_properties.is_extended_pictographic())
        {
            if (cursor >= text_size)
            {
                return finish_scan(start, cursor, single_codepoint_cluster_width<Mode, AmbiguousIsWide>(first.value));
            }
            const auto next = next_codepoint(text_, cursor);
            const auto next_properties = unicode::codepoint_properties::get(next.value);
            if (next_properties.grapheme_cluster_break == unicode::Grapheme_Cluster_Break::Other &&
                !next_properties.is_extended_pictographic())
            {
                return finish_scan(start, cursor, single_codepoint_cluster_width<Mode, AmbiguousIsWide>(first.value));
            }
        }

        grapheme_cluster_width_state<Mode, AmbiguousIsWide> width;
        width.push(first.value);
        unicode::grapheme_segmenter_state state{};
        unicode::grapheme_process_init(first.value, state);

        while (cursor < text_size)
        {
            const auto next = next_codepoint(text_, cursor);
            if (unicode::grapheme_process_breakable(next.value, state))
            {
                break;
            }
            width.push(next.value);
            cursor += next.units;
        }

        return finish_scan(start, cursor, width.width());
    }

    std::u16string_view text_{};
    std::size_t offset_{};
};

template <config::text_measurement Mode, bool AmbiguousIsWide = false>
class grapheme_range
{
  public:
    explicit grapheme_range(std::u16string_view text) noexcept : text_{text}
    {
    }

    [[nodiscard]] grapheme_iterator<Mode, AmbiguousIsWide> begin() const noexcept
    {
        return grapheme_iterator<Mode, AmbiguousIsWide>{text_};
    }

    [[nodiscard]] std::default_sentinel_t end() const noexcept
    {
        return {};
    }

  private:
    std::u16string_view text_;
};

[[nodiscard]] inline int console_glyph_width(std::u16string_view glyph) noexcept
{
    int width = 0;
    for (const auto cluster : grapheme_range<config::text_measurement::console>{glyph})
        width += cluster.width;
    return width;
}

[[nodiscard]] inline int grapheme_glyph_width(std::u16string_view glyph, bool ambiguous_is_wide) noexcept
{
    int total = 0;
    if (ambiguous_is_wide)
    {
        for (const auto cluster : grapheme_range<config::text_measurement::graphemes, true>{glyph})
            total += cluster.width;
    }
    else
    {
        for (const auto cluster : grapheme_range<config::text_measurement::graphemes, false>{glyph})
            total += cluster.width;
    }
    return total;
}

[[nodiscard]] inline int wcswidth_glyph_width(std::u16string_view glyph, bool ambiguous_is_wide) noexcept
{
    const auto glyph_size = glyph.size();
    std::size_t offset = 0;
    int width = 0;
    while (offset < glyph_size)
    {
        const auto decoded = next_codepoint(glyph, offset);
        width += wcswidth_codepoint_width(decoded.value, ambiguous_is_wide);
        offset += decoded.units;
    }
    return width;
}

template <config::text_measurement Mode, bool AmbiguousIsWide = false>
[[nodiscard]] inline int glyph_width(std::u16string_view glyph) noexcept
{
    if constexpr (Mode == config::text_measurement::console)
        return console_glyph_width(glyph);
    else if constexpr (Mode == config::text_measurement::graphemes)
        return grapheme_glyph_width(glyph, AmbiguousIsWide);
    else
        return wcswidth_glyph_width(glyph, AmbiguousIsWide);
}

template <std::ranges::contiguous_range Range>
    requires std::same_as<std::remove_cvref_t<std::ranges::range_value_t<Range>>, char16_t> &&
             std::ranges::sized_range<Range>
[[nodiscard]] inline int console_text_width(Range &&text) noexcept
{
    const std::u16string_view view{std::ranges::data(text), std::ranges::size(text)};
    int total = 0;
    for (const auto cluster : grapheme_range<config::text_measurement::console>{view})
        total += cluster.width;
    return total;
}

template <std::ranges::input_range Range>
    requires std::same_as<std::remove_cvref_t<std::ranges::range_value_t<Range>>, char16_t>
[[nodiscard]] inline int grapheme_text_width(Range &&text, bool ambiguous_is_wide) noexcept
{
    auto iterator = std::ranges::begin(text);
    const auto end = std::ranges::end(text);
    int total = 0;
    grapheme_cell_width_accumulator cluster;
    bool first = true;
    unicode::grapheme_segmenter_state state{};

    while (iterator != end)
    {
        const auto decoded = next_codepoint(iterator, end);
        if (first)
        {
            unicode::grapheme_process_init(decoded.value, state);
            cluster.push(decoded.value, ambiguous_is_wide);
            first = false;
        }
        else if (unicode::grapheme_process_breakable(decoded.value, state))
        {
            total += cluster.width(ambiguous_is_wide);
            cluster.reset();
            unicode::grapheme_process_init(decoded.value, state);
            cluster.push(decoded.value, ambiguous_is_wide);
        }
        else
        {
            cluster.push(decoded.value, ambiguous_is_wide);
        }
    }

    if (!first)
    {
        total += cluster.width(ambiguous_is_wide);
    }
    return total;
}

template <std::ranges::input_range Range>
    requires std::same_as<std::remove_cvref_t<std::ranges::range_value_t<Range>>, char16_t>
[[nodiscard]] inline int wcswidth_text_width(Range &&text, bool ambiguous_is_wide) noexcept
{
    auto iterator = std::ranges::begin(text);
    const auto end = std::ranges::end(text);
    int total = 0;
    while (iterator != end)
    {
        const auto decoded = next_codepoint(iterator, end);
        total += wcswidth_codepoint_width(decoded.value, ambiguous_is_wide);
    }
    return total;
}

[[nodiscard]] inline int text_width_for(config::text_measurement measurement, std::u16string_view text,
                                        bool ambiguous_is_wide = false) noexcept
{
    switch (measurement)
    {
    case config::text_measurement::console:
        return console_text_width(text);
    case config::text_measurement::graphemes:
        return grapheme_text_width(text, ambiguous_is_wide);
    case config::text_measurement::wcswidth:
        return wcswidth_text_width(text, ambiguous_is_wide);
    }
    return 0;
}

template <config::text_measurement Mode, bool AmbiguousIsWide = false, std::ranges::input_range Range>
    requires std::same_as<std::remove_cvref_t<std::ranges::range_value_t<Range>>, char16_t>
[[nodiscard]] inline int text_width(Range &&text) noexcept
{
    if constexpr (Mode == config::text_measurement::console)
        return console_text_width(text);
    else if constexpr (Mode == config::text_measurement::graphemes)
        return grapheme_text_width(text, AmbiguousIsWide);
    else
        return wcswidth_text_width(text, AmbiguousIsWide);
}

template <config::text_measurement Mode, bool AmbiguousIsWide = false>
[[nodiscard]] inline int text_width(std::u16string_view text) noexcept
{
    return text_width<Mode, AmbiguousIsWide>(std::views::all(text));
}

} // namespace corehost::screen

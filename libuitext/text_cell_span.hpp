#pragma once

#include <cstdint>

namespace corehost::uitext
{
// Alignment metadata for one non-continuation cell in a shaped run.
// text_offset is relative to the run text; column is relative to run.start.
struct text_cell_span
{
    static constexpr std::uint8_t width_mask = 0x03;
    static constexpr std::uint8_t complex_bit = 0x04;
    static constexpr std::uint8_t whitespace_bit = 0x08;

    std::uint32_t text_offset{};
    std::uint16_t column{};
    std::uint8_t text_length{};
    std::uint8_t flags{};

    [[nodiscard]] constexpr std::uint8_t column_width() const noexcept
    {
        return static_cast<std::uint8_t>(flags & width_mask);
    }

    [[nodiscard]] constexpr bool complex() const noexcept
    {
        return (flags & complex_bit) != 0;
    }

    [[nodiscard]] constexpr bool whitespace() const noexcept
    {
        return (flags & whitespace_bit) != 0;
    }

    friend constexpr bool operator==(const text_cell_span &, const text_cell_span &) noexcept = default;
};

static_assert(sizeof(text_cell_span) == 8);
} // namespace corehost::uitext

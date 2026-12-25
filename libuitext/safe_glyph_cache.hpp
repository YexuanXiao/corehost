#pragma once

// Only characters in these ranges may enter the persistent per-scalar glyph
// cache.
// The table excludes combining marks and characters whose glyph depends on
// contextual shaping; those must be rendered from transient shaped runs instead.

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>

namespace corehost::uitext
{
struct bmp_glyph_range
{
    std::uint16_t first{};
    std::uint16_t last{};
};

inline constexpr std::array<bmp_glyph_range, 56> safe_bmp_glyph_ranges{{
    {0x0021, 0x007E}, {0x00A1, 0x00AC}, {0x00AE, 0x02FF}, {0x0370, 0x03FF}, {0x0400, 0x0482}, {0x048A, 0x04FF},
    {0x0500, 0x052F}, {0x0530, 0x058F}, {0x10A0, 0x10FF}, {0x1200, 0x137C}, {0x1400, 0x167F}, {0x1E00, 0x1EFF},
    {0x1F00, 0x1FFF}, {0x2010, 0x2027}, {0x2030, 0x205E}, {0x2070, 0x209F}, {0x20A0, 0x20CF}, {0x2100, 0x214F},
    {0x2150, 0x218F}, {0x2190, 0x21FF}, {0x2200, 0x22FF}, {0x2300, 0x23FF}, {0x2460, 0x24FF}, {0x2500, 0x257F},
    {0x2580, 0x259F}, {0x25A0, 0x25FF}, {0x2600, 0x26FF}, {0x2700, 0x27BF}, {0x27C0, 0x27EF}, {0x27F0, 0x27FF},
    {0x2800, 0x28FF}, {0x2900, 0x297F}, {0x2980, 0x29FF}, {0x2A00, 0x2AFF}, {0x2B00, 0x2BFF}, {0x2E80, 0x2EFF},
    {0x2F00, 0x2FDF}, {0x2FF0, 0x2FFF}, {0x3001, 0x3029}, {0x3030, 0x303F}, {0x3041, 0x3096}, {0x309B, 0x309F},
    {0x30A0, 0x30FF}, {0x3100, 0x312F}, {0x3130, 0x318F}, {0x3200, 0x32FF}, {0x3300, 0x33FF}, {0x3400, 0x4DBF},
    {0x4E00, 0x9FFF}, {0xAC00, 0xD7A3}, {0xE000, 0xF8FF}, {0xF900, 0xFAFF}, {0xFB00, 0xFB1D}, {0xFB1F, 0xFB4F},
    {0xFE30, 0xFE4F}, {0xFF00, 0xFFEF},
}};

consteval std::array<std::uint64_t, 0x10000 / 64> make_safe_bmp_glyph_bits() noexcept
{
    std::array<std::uint64_t, 0x10000 / 64> bits{};
    for (const auto &range : safe_bmp_glyph_ranges)
    {
        for (std::uint32_t value = range.first; value <= range.last; ++value)
        {
            bits[value >> 6] |= std::uint64_t{1} << (value & 63);
        }
    }
    return bits;
}

inline constexpr auto safe_bmp_glyph_bits = make_safe_bmp_glyph_bits();

[[nodiscard]] constexpr bool is_ascii_printable(char16_t scalar) noexcept
{
    const auto value = static_cast<std::uint16_t>(scalar);
    return value >= 0x21 && value <= 0x7E;
}

[[nodiscard]] constexpr bool is_safe_non_ascii_glyph_cache_key(char16_t scalar) noexcept
{
    const auto value = static_cast<std::uint16_t>(scalar);
    assert(value > 0x7F);
    return (safe_bmp_glyph_bits[value >> 6] >> (value & 63)) & 1;
}

[[nodiscard]] constexpr bool is_safe_glyph_cache_key(char16_t scalar) noexcept
{
    const auto value = static_cast<std::uint16_t>(scalar);
    // ASCII is the overwhelmingly common case; avoid touching the bitmap.
    if (value <= 0x7F)
    {
        return is_ascii_printable(scalar);
    }
    return is_safe_non_ascii_glyph_cache_key(scalar);
}

static_assert(is_safe_glyph_cache_key(u'\u0021'));
static_assert(is_safe_glyph_cache_key(u'\u007E'));
static_assert(!is_safe_glyph_cache_key(u'\u0020'));
static_assert(!is_safe_glyph_cache_key(u'\u007F'));
} // namespace corehost::uitext

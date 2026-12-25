#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace corehost
{
namespace detail
{
constexpr int SLOTS = 32;
constexpr int SHIFT = 27;
constexpr std::uint32_t MULTIPLIER = 150812695u;

// 32 槽完美哈希表。
// 25 个空白字符各占唯一槽；其余 7 个空槽填 ASCII 空格。
inline constexpr std::array<char16_t, SLOTS> TABLE = {
    u'\u200a', u'\u2028', u'\u2029', u' ',                 // 0..3
    u' ',      u' ',      u' ',      u' ',                 // 4..7   空槽
    u'\u1680', u'\u202f', u'\t',     u'\n',                // 8..11
    u'\u000b', u'\u000c', u'\r',     u'\u3000',            // 12..15
    u' ',      u' ',      u' ',                            // 16..18 空槽
    u'\u00a0', u'\u2000', u'\u0085',                       // 19..21
    u'\u2001', u'\u2002', u'\u2003', u'\u2004', u'\u2005', // 22..26
    u'\u2006', u'\u2007', u'\u2008', u'\u2009', u'\u205f'  // 27..31
};

static_assert(TABLE.size() == SLOTS, "table must have 32 slots");
} // namespace detail
[[nodiscard]] inline constexpr bool is_white_space(char16_t c) noexcept
{
    std::uint32_t idx = (detail::MULTIPLIER * static_cast<std::uint32_t>(c)) >> detail::SHIFT;
    return detail::TABLE[idx] == c;
}

static_assert(is_white_space(u' '));
static_assert(is_white_space(u'\u3000'));
static_assert(!is_white_space(u'A'));
} // namespace corehost

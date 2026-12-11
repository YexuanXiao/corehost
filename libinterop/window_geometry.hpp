#pragma once

#include <cassert>
#include <cstdint>
#include <limits>

namespace corehost::interop
{
// Real window dimensions are bounded by the Win32 SHORT range. Positions stay
// 32-bit because desktop origins can exceed INT16_MAX on multi-monitor setups.
using window_dimension = std::int16_t;
using window_coordinate = std::int32_t;
// Signed client-area offset used by WM_MOUSE* coordinates and wheel deltas.
using window_offset = std::int16_t;

struct window_extent
{
    window_dimension width{};
    window_dimension height{};

    friend constexpr bool operator==(const window_extent &, const window_extent &) noexcept = default;
};

struct window_rect
{
    window_coordinate x{};
    window_coordinate y{};
    window_dimension width{};
    window_dimension height{};
};

static_assert(sizeof(window_extent) == 4);
static_assert(sizeof(window_rect) == 12);

// UI-thread publication uses one 32-bit atomic instead of a 64-bit packed
// value. Window dimensions are bounded by INT16_MAX, so both fit in 16 bits.
[[nodiscard]] constexpr std::uint32_t pack_window_extent(window_extent size) noexcept
{
    assert(size.width >= 0 && size.height >= 0);
    return (static_cast<std::uint32_t>(size.width) << 16) | static_cast<std::uint16_t>(size.height);
}

[[nodiscard]] constexpr window_extent unpack_window_extent(std::uint32_t packed) noexcept
{
    return {static_cast<window_dimension>(packed >> 16), static_cast<window_dimension>(packed & 0xFFFFu)};
}
} // namespace corehost::interop

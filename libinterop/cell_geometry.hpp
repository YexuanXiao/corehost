#pragma once

#include "win32_types.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace corehost::interop
{
// Visible terminal grid dimensions. Win32 console coordinates are SHORT, so
// uint16 storage is sufficient and keeps extents compact.
using column_count = std::uint16_t;
using row_count = std::uint16_t;
using compact_column_count = std::uint16_t;
using cell_count = std::uint64_t; // 64-bit because columns * rows * 2 can exceed 32 bits

struct cell_extent
{
    column_count columns{};
    row_count rows{};

    friend constexpr bool operator==(const cell_extent &, const cell_extent &) noexcept = default;
};

struct cell_rect
{
    column_count x{};
    row_count y{};
    column_count width{};
    row_count height{};

    friend constexpr bool operator==(const cell_rect &, const cell_rect &) noexcept = default;
};

// Checked conversion for computed size_t regions. Prefer aggregate
// initialization for literals/known cell counts.
[[nodiscard]] constexpr cell_rect make_cell_rect(std::size_t x_value, std::size_t y_value, std::size_t width_value,
                                                 std::size_t height_value) noexcept
{
    assert(x_value <= std::numeric_limits<column_count>::max());
    assert(y_value <= std::numeric_limits<row_count>::max());
    assert(width_value <= std::numeric_limits<column_count>::max());
    assert(height_value <= std::numeric_limits<row_count>::max());
    return cell_rect{static_cast<column_count>(x_value), static_cast<row_count>(y_value),
                     static_cast<column_count>(width_value), static_cast<row_count>(height_value)};
}

// Cell position is kept signed for legacy viewport/clamping paths.
struct cell_position
{
    std::int32_t x{};
    std::int32_t y{};
};

static_assert(sizeof(cell_extent) == 4);
static_assert(sizeof(cell_rect) == 8);
static_assert(sizeof(cell_position) == 8);

// Internal grid dimensions are created from size_t counts that are known to
// fit the Win32 console range. Keep the check at the boundary instead of
// silently truncating in the middle of layout code.
[[nodiscard]] constexpr column_count to_column_count(std::size_t value) noexcept
{
    assert(value <= std::numeric_limits<column_count>::max());
    return static_cast<column_count>(value);
}

[[nodiscard]] constexpr row_count to_row_count(std::size_t value) noexcept
{
    assert(value <= std::numeric_limits<row_count>::max());
    return static_cast<row_count>(value);
}

[[nodiscard]] constexpr cell_extent to_cell_extent(std::size_t columns, std::size_t rows) noexcept
{
    assert(columns <= std::numeric_limits<column_count>::max());
    assert(rows <= std::numeric_limits<row_count>::max());
    return cell_extent{static_cast<column_count>(columns), static_cast<row_count>(rows)};
}

[[nodiscard]] constexpr std::uint32_t pack_cell_extent(cell_extent value) noexcept
{
    return static_cast<std::uint32_t>(value.columns) | (static_cast<std::uint32_t>(value.rows) << 16);
}

[[nodiscard]] constexpr cell_extent unpack_cell_extent(std::uint32_t value) noexcept
{
    return cell_extent{static_cast<column_count>(value & 0xFFFFu), static_cast<row_count>(value >> 16)};
}

// Win32 console sizes are SHORT and only valid when non-negative. This is the
// only conversion point for COORD-based console sizes.
[[nodiscard]] constexpr cell_extent from_console_size(win32::coord value) noexcept
{
    assert(value.x >= 0 && value.y >= 0);
    return cell_extent{static_cast<column_count>(value.x), static_cast<row_count>(value.y)};
}

[[nodiscard]] constexpr win32::coord to_console_size(cell_extent value) noexcept
{
    assert(value.columns <= std::numeric_limits<std::int16_t>::max());
    assert(value.rows <= std::numeric_limits<std::int16_t>::max());
    return win32::coord{static_cast<std::int16_t>(value.columns), static_cast<std::int16_t>(value.rows)};
}

[[nodiscard]] constexpr cell_position from_console_position(win32::coord value) noexcept
{
    return cell_position{value.x, value.y};
}

[[nodiscard]] constexpr win32::coord to_console_position(cell_position value) noexcept
{
    assert(value.x >= std::numeric_limits<std::int16_t>::min() && value.x <= std::numeric_limits<std::int16_t>::max());
    assert(value.y >= std::numeric_limits<std::int16_t>::min() && value.y <= std::numeric_limits<std::int16_t>::max());
    return win32::coord{static_cast<std::int16_t>(value.x), static_cast<std::int16_t>(value.y)};
}

// Convert an inclusive Win32 SMALL_RECT into the internal cell rectangle.
[[nodiscard]] constexpr cell_rect from_console_rect(win32::small_rect value) noexcept
{
    assert(value.left >= 0 && value.top >= 0);
    assert(value.right >= value.left && value.bottom >= value.top);
    const auto width = static_cast<std::uint32_t>(value.right) - static_cast<std::uint32_t>(value.left) + 1;
    const auto height = static_cast<std::uint32_t>(value.bottom) - static_cast<std::uint32_t>(value.top) + 1;
    assert(width <= std::numeric_limits<column_count>::max());
    assert(height <= std::numeric_limits<row_count>::max());
    return cell_rect{static_cast<column_count>(value.left), static_cast<row_count>(value.top),
                     static_cast<column_count>(width), static_cast<row_count>(height)};
}

// Convert an internal cell rectangle back to an inclusive SMALL_RECT.
[[nodiscard]] constexpr win32::small_rect to_console_rect(cell_rect value) noexcept
{
    assert(value.width > 0 && value.height > 0);
    assert(static_cast<std::uint32_t>(value.x) + value.width - 1 <= std::numeric_limits<std::int16_t>::max());
    assert(static_cast<std::uint32_t>(value.y) + value.height - 1 <= std::numeric_limits<std::int16_t>::max());
    return win32::small_rect{static_cast<std::int16_t>(value.x), static_cast<std::int16_t>(value.y),
                             static_cast<std::int16_t>(value.x + value.width - 1),
                             static_cast<std::int16_t>(value.y + value.height - 1)};
}
} // namespace corehost::interop

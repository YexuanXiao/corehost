#pragma once

#include "win32_types.hpp"

#include <cstdint>

namespace corehost::interop
{
using atlas_dimension = std::uint16_t;
using glyph_dimension = std::int16_t;
using font_dimension = std::int16_t;
using text_offset = std::uint32_t; // matches uitext color-span payloads
using text_length = std::uint32_t;

struct atlas_extent
{
    atlas_dimension width{};
    atlas_dimension height{};
};

struct glyph_extent
{
    glyph_dimension width{};
    glyph_dimension height{};
};

// Win32 console font size, in its own logical pixel units. This is not a
// cell-grid extent and must not be mixed with cell_extent.
struct font_extent
{
    font_dimension width{};
    font_dimension height{};

    friend constexpr bool operator==(const font_extent &, const font_extent &) noexcept = default;
};

[[nodiscard]] constexpr font_extent from_console_font(win32::coord value) noexcept
{
    return font_extent{value.x, value.y};
}

[[nodiscard]] constexpr win32::coord to_console_font(font_extent value) noexcept
{
    return win32::coord{value.width, value.height};
}

static_assert(sizeof(atlas_extent) == 4);
static_assert(sizeof(glyph_extent) == 4);
static_assert(sizeof(font_extent) == 4);
} // namespace corehost::interop

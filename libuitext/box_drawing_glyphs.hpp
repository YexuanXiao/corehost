#pragma once

#include <cstdint>
#include <span>

namespace corehost::uitext::box_drawing
{
// Box Drawing characters are rendered from cell-relative line geometry
// instead of the font's glyph outlines. Font glyphs carry anti-aliased
// end caps which produce visible joints when identical glyphs are stacked
// on adjacent rows. This covers U+2500..U+259F, matching the range that
// Windows Terminal maps to its builtin glyphs.
[[nodiscard]] bool contains(char16_t scalar) noexcept;

// Rasterizes one cell-sized alpha mask. The caller passes the exact cell
// pixel width/height and a zero-filled buffer.
[[nodiscard]] bool rasterize(char16_t scalar, std::uint32_t width, std::uint32_t height,
                             std::span<std::uint8_t> alpha) noexcept;
} // namespace corehost::uitext::box_drawing

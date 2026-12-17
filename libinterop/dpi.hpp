#pragma once

#include "libinterop/render_geometry.hpp"

#include <cassert>
#include <cmath>
#include <cstdint>

namespace corehost::interop
{

// A DIP is defined as 1/96 inch. DPI is only valid after the window has
// resolved it (initial placement or WM_DPICHANGED); do not use 0 or 96 as a
// runtime fallback.
inline constexpr std::uint32_t reference_dpi = 96;

[[nodiscard]] inline float dpi_scale(std::uint32_t dpi) noexcept
{
    assert(dpi != 0);
    return static_cast<float>(dpi) / static_cast<float>(reference_dpi);
}

[[nodiscard]] inline dip pixels_to_dip(float pixels, std::uint32_t dpi) noexcept
{
    return static_cast<dip>(pixels) / dpi_scale(dpi);
}

[[nodiscard]] inline dip pixels_to_dip(int pixels, std::uint32_t dpi) noexcept
{
    return pixels_to_dip(static_cast<float>(pixels), dpi);
}

[[nodiscard]] inline int dip_to_pixels_ceil(dip value, std::uint32_t dpi) noexcept
{
    return static_cast<int>(std::ceil(static_cast<float>(value) * dpi_scale(dpi)));
}

} // namespace corehost::interop

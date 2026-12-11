#pragma once

#include "libinterop/text_geometry.hpp"

#include <cstdint>

namespace corehost::uitext
{
inline constexpr std::uint32_t no_glyph_color = 0xFFFFFFFFu;

struct atlas_region
{
    interop::atlas_dimension x{};
    interop::atlas_dimension y{};
    interop::atlas_dimension width{};
    interop::atlas_dimension height : 15 {};
    std::uint16_t transient : 1 {};
    std::int32_t left{};
    std::int32_t top{};
    std::uint32_t color{0xFFFFFFFFu};
};

static_assert(sizeof(atlas_region) == 20);
} // namespace corehost::uitext

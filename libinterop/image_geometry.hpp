#pragma once

#include <cstdint>

namespace corehost::interop
{
// Image textures may be larger than the window; keep them 32-bit.
using image_dimension = std::uint32_t;
using texture_dimension = std::uint32_t;

struct image_extent
{
    image_dimension width{};
    image_dimension height{};
};

struct texture_extent
{
    texture_dimension width{};
    texture_dimension height{};
};

static_assert(sizeof(image_extent) == 8);
static_assert(sizeof(texture_extent) == 8);
} // namespace corehost::interop

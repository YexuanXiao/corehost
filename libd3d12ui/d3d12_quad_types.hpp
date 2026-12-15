#pragma once

#include "libinterop/render_geometry.hpp"

#include <cstddef>
#include <cstdint>

namespace corehost::d3d12ui
{
struct text_quad
{
    interop::render x{};
    interop::render y{};
    interop::render width{};
    interop::render height{};
    interop::render u0{};
    interop::render v0{};
    interop::render u1{};
    interop::render v1{};
    interop::render r{1.0f};
    interop::render g{1.0f};
    interop::render b{1.0f};
    interop::render a{1.0f};
};

static_assert(sizeof(text_quad) == 12 * sizeof(interop::render));
static_assert(offsetof(text_quad, u0) == 4 * sizeof(interop::render));
static_assert(offsetof(text_quad, r) == 8 * sizeof(interop::render));

struct image_quad
{
    std::uint32_t texture_id{};
    text_quad quad;
};
} // namespace corehost::d3d12ui

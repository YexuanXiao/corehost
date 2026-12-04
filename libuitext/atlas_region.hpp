#pragma once

#include <cstdint>

namespace corehost::uitext
{
struct atlas_region
{
    std::uint16_t x{};
    std::uint16_t y{};
    std::uint16_t width{};
    std::uint16_t height : 15 {};
    std::uint16_t transient : 1 {};
    std::int32_t left{};
    std::int32_t top{};
};

static_assert(sizeof(atlas_region) == 16);
} // namespace corehost::uitext

#pragma once

#include <cstdint>

namespace corehost::d3d12ui
{
struct text_quad
{
    float x{};
    float y{};
    float width{};
    float height{};
    float u0{};
    float v0{};
    float u1{};
    float v1{};
    float r{1.0f};
    float g{1.0f};
    float b{1.0f};
    float a{1.0f};
};

struct image_quad
{
    std::uint32_t texture_id{};
    text_quad quad;
};
} // namespace corehost::d3d12ui

#pragma once

#include "console_theme.hpp"
#include "libd3d12ui/d3d12_window_renderer.hpp"
#include "libscreen/screen_buffer.hpp"
#include "utility/raw_buffer.hpp"
#include "libscrollbar/scrollbar.hpp"
#include "libinterop/render_geometry.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace corehost::window::quad_utils
{
inline void set_tint(d3d12ui::text_quad &quad, config::console_color color, interop::render alpha = 1.0f) noexcept
{
    quad.r = static_cast<interop::render>(color.r) / 255.0f;
    quad.g = static_cast<interop::render>(color.g) / 255.0f;
    quad.b = static_cast<interop::render>(color.b) / 255.0f;
    quad.a = alpha;
}

inline bool has_attribute(const screen::text_style &style, screen::text_style_attribute attribute) noexcept
{
    return (style.attributes & screen::text_style_attribute_bit(attribute)) != 0;
}

inline void add_line_quad(utility::raw_byte_vector<d3d12ui::text_quad> &quads, interop::render x, interop::render y,
                          interop::render width, interop::render height, config::console_color color,
                          interop::render sample, interop::render alpha) noexcept
{
    d3d12ui::text_quad quad{
        .x = x,
        .y = y,
        .width = width,
        .height = height,
        .u0 = sample,
        .v0 = sample,
        .u1 = sample,
        .v1 = sample,
    };
    set_tint(quad, color, alpha);
    quads.push_back(quad);
}

inline void add_mask_quad(utility::raw_byte_vector<d3d12ui::text_quad> &quads, interop::render x, interop::render y,
                          interop::render width, interop::render height, interop::render u0, interop::render v0,
                          interop::render u1, interop::render v1, config::console_color color, interop::render alpha)
{
    d3d12ui::text_quad quad{
        .x = x,
        .y = y,
        .width = width,
        .height = height,
        .u0 = u0,
        .v0 = v0,
        .u1 = u1,
        .v1 = v1,
    };
    set_tint(quad, color, alpha);
    quads.push_back(quad);
}

struct mask_point
{
    interop::render x{};
    interop::render y{};
};

static bool point_in_polygon(const std::array<mask_point, 64> &points, int count, interop::render x,
                             interop::render y) noexcept
{
    bool inside = false;
    for (int i = 0, j = count - 1; i < count; j = i++)
    {
        const auto &a = points[static_cast<interop::array_index>(i)];
        const auto &b = points[static_cast<interop::array_index>(j)];
        if (((a.y > y) != (b.y > y)) && (x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x))
        {
            inside = !inside;
        }
    }
    return inside;
}

// Scrollbar masks are fixed at 32x32 with no supersampling. This is a
// deliberate performance/quality tradeoff: generation happens once, the
// thumb uses 9-slice, and arrows are scaled to their 10x9 DIP visual size.
// No per-DPI mask regeneration or runtime configuration.

static std::array<std::uint8_t, scrollbar::mask_size * scrollbar::mask_size> make_arrow_mask(bool down) noexcept
{
    constexpr int width = scrollbar::mask_size;
    constexpr int height = scrollbar::mask_size;
    const auto w = static_cast<interop::render>(width);
    const auto h = static_cast<interop::render>(height);
    // Rounded corners: 20% of the short side. The arrow is later scaled
    // from the fixed 32x32 mask to its 14x14 DIP visual size.
    const auto radius = std::min(w, h) * scrollbar::arrow_radius_ratio;
    const mask_point vertices[3]{
        {w * 0.5f, h * 0.06f},
        {w * scrollbar::arrow_side, h * scrollbar::arrow_side},
        {w * scrollbar::arrow_top, h * scrollbar::arrow_side},
    };
    std::array<mask_point, 64> polygon{};
    int count = 0;

    for (int i = 0; i < 3; ++i)
    {
        const auto &previous = vertices[(i + 2) % 3];
        const auto &current = vertices[i];
        const auto &next = vertices[(i + 1) % 3];
        const auto previous_length = std::hypot(previous.x - current.x, previous.y - current.y);
        const auto next_length = std::hypot(next.x - current.x, next.y - current.y);
        const auto start = mask_point{current.x + (previous.x - current.x) * radius / previous_length,
                                      current.y + (previous.y - current.y) * radius / previous_length};
        const auto end = mask_point{current.x + (next.x - current.x) * radius / next_length,
                                    current.y + (next.y - current.y) * radius / next_length};
        polygon[static_cast<interop::array_index>(count++)] = start;
        for (int step = 1; step <= 12; ++step)
        {
            const auto t = static_cast<interop::render>(step) / 12.0f;
            const auto one_minus = 1.0f - t;
            polygon[static_cast<interop::array_index>(count++)] =
                mask_point{one_minus * one_minus * start.x + 2.0f * one_minus * t * current.x + t * t * end.x,
                           one_minus * one_minus * start.y + 2.0f * one_minus * t * current.y + t * t * end.y};
        }
    }

    std::array<std::uint8_t, scrollbar::mask_size * scrollbar::mask_size> mask{};
    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            const auto px = static_cast<interop::render>(x) + 0.5f;
            const auto py = static_cast<interop::render>(y) + 0.5f;
            mask[static_cast<interop::array_index>(y) * width + x] = point_in_polygon(polygon, count, px, py) ? 255 : 0;
        }
    }
    if (down)
    {
        for (int y = 0; y < height / 2; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                std::swap(mask[static_cast<interop::array_index>(y) * width + x],
                          mask[static_cast<interop::array_index>(height - 1 - y) * width + x]);
            }
        }
    }
    return mask;
}
static std::array<std::uint8_t, scrollbar::mask_size * scrollbar::mask_size> make_thumb_mask() noexcept
{
    constexpr int size = scrollbar::mask_size;
    constexpr interop::render radius = static_cast<interop::render>(size) * scrollbar::thumb_cap_ratio;
    constexpr int samples = scrollbar::mask_samples;
    std::array<std::uint8_t, size * size> mask{};
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            int covered = 0;
            for (int sy = 0; sy < samples; ++sy)
            {
                for (int sx = 0; sx < samples; ++sx)
                {
                    const auto px =
                        static_cast<interop::render>(x) + (static_cast<interop::render>(sx) + 0.5f) / samples;
                    const auto py =
                        static_cast<interop::render>(y) + (static_cast<interop::render>(sy) + 0.5f) / samples;
                    const auto cx = std::clamp(px, radius, static_cast<interop::render>(size) - radius);
                    const auto cy = std::clamp(py, radius, static_cast<interop::render>(size) - radius);
                    covered += std::hypot(px - cx, py - cy) <= radius ? 1 : 0;
                }
            }
            mask[static_cast<interop::array_index>(y) * size + x] =
                static_cast<std::uint8_t>(covered * 255 / (samples * samples));
        }
    }
    return mask;
}

} // namespace corehost::window::quad_utils

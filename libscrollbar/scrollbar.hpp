#pragma once

#include "libinterop/render_geometry.hpp"
#include "libinterop/virtual_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace corehost::scrollbar
{

struct geometry
{
    interop::render x{};
    interop::render y{};
    interop::render width{};
    interop::render height{};
    interop::render track_y{};
    interop::render track_height{};
    interop::render thumb_y{};
    interop::render thumb_height{};
    bool visible{};
};

enum class hit_target : std::uint8_t
{
    none,
    arrow_up,
    above_thumb,
    thumb,
    below_thumb,
    arrow_down,
};

struct state
{
    interop::virtual_row_count total_rows{};
    interop::row_count visible_rows{};
    interop::scroll_render top_row{};
};

static_assert(sizeof(state) == 16);

// Geometry constants.
inline constexpr interop::render default_width = 16.f;
inline constexpr interop::render arrow_height = 24.f;
inline constexpr interop::render arrow_visual_margin = 8.f;
inline constexpr interop::render arrow_visual_width = 12.f;
inline constexpr interop::render arrow_visual_height = 9.f;
static_assert(arrow_visual_width > arrow_visual_height, "scrollbar arrows must stay visually flat");
inline constexpr interop::render track_inset = 26.f;
inline constexpr interop::render minimum_thumb_height = 24.f;

// Fixed mask constants. The masks are deliberately fixed at 32x32 with no
// supersampling: generation happens once, atlas usage is bounded, and the
// slight blur from scaling arrows to 14x14 DIP is accepted.
inline constexpr int mask_size = 32;
inline constexpr int mask_samples = 1;
inline constexpr interop::render arrow_radius_ratio = 0.2f;
inline constexpr interop::render arrow_top = 0.06f;
inline constexpr interop::render arrow_side = 0.94f;

// Drawing constants.
inline constexpr interop::render thin_thumb_width = 2.f;
inline constexpr interop::render expanded_thumb_width = 8.f;
inline constexpr interop::render thumb_right_margin = 4.f;
inline constexpr interop::render arrow_center_from_right = 8.f;
inline constexpr interop::render thumb_cap_ratio = 0.5f;
inline constexpr std::uint32_t thumb_mask_key = 0x53424Du;
inline constexpr std::uint32_t arrow_up_mask_key = 0x534255u;
inline constexpr std::uint32_t arrow_down_mask_key = 0x534144u;
inline constexpr interop::render track_alpha = 0.055f;
inline constexpr interop::render thumb_alpha = 0.54f;
inline constexpr int expand_frames = 8;

[[nodiscard]] inline interop::virtual_row_count max_top(const state &value) noexcept
{
    return value.total_rows > value.visible_rows ? value.total_rows - value.visible_rows : 0;
}

[[nodiscard]] inline geometry compute(interop::render x, interop::render y, interop::render width,
                                      interop::render height, const state &value,
                                      interop::render arrow_size = arrow_height) noexcept
{
    geometry result{.x = x, .y = y, .width = width, .height = height};
    const auto track_y = y + arrow_size;
    const auto track_height = height - 2.0f * arrow_size;
    result.track_y = track_y;
    result.track_height = track_height;
    if (value.visible_rows == 0 || value.total_rows <= value.visible_rows || track_height <= 0.0f)
    {
        return result;
    }

    result.visible = true;
    const auto thumb = std::clamp(track_height * static_cast<interop::render>(value.visible_rows) /
                                      static_cast<interop::render>(value.total_rows),
                                  std::min(minimum_thumb_height, track_height), track_height);
    const auto top = std::min(value.top_row, static_cast<interop::scroll_render>(max_top(value)));
    const auto fraction = max_top(value) == 0
                              ? 0.0f
                              : static_cast<interop::render>(top / static_cast<interop::scroll_render>(max_top(value)));
    result.thumb_height = thumb;
    result.thumb_y = track_y + (track_height - thumb) * fraction;
    return result;
}

[[nodiscard]] inline hit_target hit_test(const geometry &value, interop::render x, interop::render y) noexcept
{
    if (!value.visible || x < value.x || x >= value.x + value.width || y < value.y || y >= value.y + value.height)
    {
        return hit_target::none;
    }
    if (y < value.track_y)
    {
        return hit_target::arrow_up;
    }
    if (y >= value.track_y + value.track_height)
    {
        return hit_target::arrow_down;
    }
    if (y < value.thumb_y)
    {
        return hit_target::above_thumb;
    }
    if (y >= value.thumb_y + value.thumb_height)
    {
        return hit_target::below_thumb;
    }
    return hit_target::thumb;
}

[[nodiscard]] inline interop::scroll_render top_from_pointer(const geometry &value, interop::render pointer_y,
                                                             interop::render grab_offset, const state &scroll) noexcept
{
    const auto travel = std::max(0.0f, value.track_height - value.thumb_height);
    if (travel <= 0.0f || max_top(scroll) == 0)
    {
        return 0.0;
    }

    const auto position = std::clamp(pointer_y - value.track_y - grab_offset, 0.0f, travel);
    return static_cast<interop::scroll_render>(max_top(scroll)) * (position / travel);
}

[[nodiscard]] inline interop::render grab_offset(const geometry &value, interop::render pointer_y) noexcept
{
    return std::clamp(pointer_y - value.thumb_y, 0.0f, value.thumb_height);
}

} // namespace corehost::scrollbar

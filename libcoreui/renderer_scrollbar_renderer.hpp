#pragma once

#include "console_theme.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "renderer_quad_utils.hpp"
#include "renderer_scrollbar_state.hpp"
#include "libscrollbar/scrollbar.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace corehost::window::renderer_scrollbar
{
namespace detail
{
inline void append_track(renderer_quad_cache &quads, interop::render width, interop::render scrollbar_width,
                         interop::render height, interop::render sample, interop::render expand,
                         config::console_color color)
{
    if (expand == 0.0f)
    {
        return;
    }
    quads.add_text_line(width - scrollbar_width, 0.0f, scrollbar_width, height, color, sample,
                        scrollbar::track_alpha * expand);
}

inline void append_thumb(renderer_quad_cache &quads, renderer_glyph_cache &glyphs, const scrollbar::geometry &geometry,
                         interop::render thumb_x, interop::render thumb_width, interop::render scale,
                         interop::render atlas_scale, interop::render sample, config::console_color thumb_color)
{
    static const auto thumb_mask = quad_utils::make_thumb_mask();
    const auto *thumb_region =
        glyphs.find_mask(scrollbar::thumb_mask_key, scrollbar::mask_size, scrollbar::mask_size, thumb_mask);
    if (thumb_region == nullptr)
    {
        quads.add_text_line(thumb_x, geometry.thumb_y, thumb_width, geometry.thumb_height, thumb_color, sample,
                            scrollbar::thumb_alpha);
        return;
    }
    const auto cap =
        std::min(scrollbar::expanded_thumb_width * scrollbar::thumb_cap_ratio * scale, geometry.thumb_height * 0.5f);
    const auto u0 = static_cast<interop::render>(thumb_region->x) * atlas_scale;
    const auto u1 = static_cast<interop::render>(thumb_region->x + scrollbar::mask_size) * atlas_scale;
    const auto v0 = static_cast<interop::render>(thumb_region->y) * atlas_scale;
    const auto v1 = static_cast<interop::render>(thumb_region->y + scrollbar::mask_size) * atlas_scale;
    const auto vm = static_cast<interop::render>(thumb_region->y + scrollbar::mask_size / 2) * atlas_scale;
    quads.add_text_mask(thumb_x, geometry.thumb_y, thumb_width, cap, u0, v0, u1, vm, thumb_color,
                        scrollbar::thumb_alpha);
    quads.add_text_mask(thumb_x, geometry.thumb_y + cap, thumb_width,
                        std::max(0.0f, geometry.thumb_height - cap * 2.0f), u0, vm, u1, vm, thumb_color,
                        scrollbar::thumb_alpha);
    quads.add_text_mask(thumb_x, geometry.thumb_y + geometry.thumb_height - cap, thumb_width, cap, u0, vm, u1, v1,
                        thumb_color, scrollbar::thumb_alpha);
}

inline void append_arrows(renderer_quad_cache &quads, renderer_glyph_cache &glyphs, config::console_color color,
                          config::console_color pressed_color, interop::render width, interop::render height,
                          interop::render scale, interop::render atlas_scale, interop::render expand, int arrow_pressed)
{
    static const auto up_mask = quad_utils::make_arrow_mask(false);
    static const auto down_mask = quad_utils::make_arrow_mask(true);
    const auto arrow_center = width - scrollbar::arrow_center_from_right * scale;
    const auto arrow_width = scrollbar::arrow_visual_width * scale;
    const auto arrow_height = scrollbar::arrow_visual_height * scale;
    const auto arrow_margin = scrollbar::arrow_visual_margin * scale;
    const auto arrow_color = color;
    const auto pressed_arrow_color = pressed_color;
    const auto *up =
        glyphs.find_mask(scrollbar::arrow_up_mask_key, scrollbar::mask_size, scrollbar::mask_size, up_mask);
    const auto *down =
        glyphs.find_mask(scrollbar::arrow_down_mask_key, scrollbar::mask_size, scrollbar::mask_size, down_mask);
    if (up == nullptr || down == nullptr)
    {
        return;
    }
    // Both inserts may reallocate the flat map. Re-fetch after the second
    // lookup so neither pointer is used from before the second insertion.
    up = glyphs.find_mask(scrollbar::arrow_up_mask_key, scrollbar::mask_size, scrollbar::mask_size, up_mask);
    down = glyphs.find_mask(scrollbar::arrow_down_mask_key, scrollbar::mask_size, scrollbar::mask_size, down_mask);
    assert(up != nullptr && down != nullptr);
    for (int i = 0; i < 2; ++i)
    {
        const auto *region = i == 0 ? up : down;
        if (region == nullptr)
        {
            continue;
        }
        const bool pressed = arrow_pressed == i;
        const auto pressed_scale = pressed ? 0.8f : 1.0f;
        const auto draw_width = arrow_width * pressed_scale;
        const auto draw_height = arrow_height * pressed_scale;
        const auto u0 = static_cast<interop::render>(region->x) * atlas_scale;
        const auto v0 = static_cast<interop::render>(region->y) * atlas_scale;
        const auto base_y = i == 0 ? arrow_margin : height - arrow_margin - arrow_height;
        const auto draw_y = base_y + (arrow_height - draw_height) * 0.5f;
        const auto color = pressed ? pressed_arrow_color : arrow_color;
        quads.add_text_mask(std::round(arrow_center - draw_width * 0.5f), std::round(draw_y), draw_width, draw_height,
                            u0, v0, static_cast<interop::render>(region->x + scrollbar::mask_size) * atlas_scale,
                            static_cast<interop::render>(region->y + scrollbar::mask_size) * atlas_scale, color,
                            pressed ? 1.0f : scrollbar::thumb_alpha * expand);
    }
}
} // namespace detail

inline void append(renderer_quad_cache &quads, renderer_glyph_cache &glyphs, const config::color_scheme &scheme,
                   bool alternate, const scrollbar::state &state, interop::window_dimension client_width,
                   interop::window_dimension client_height, interop::column_count columns, interop::row_count rows,
                   interop::render cell_width, interop::render cell_height, unsigned dpi, interop::render atlas_scale,
                   const renderer_scrollbar_state &visual, int arrow_pressed)
{
    if (alternate || state.visible_rows == 0 || state.total_rows <= state.visible_rows)
    {
        return;
    }
    const interop::render scale = interop::dpi_scale(dpi);
    const auto width = client_width > 0 ? static_cast<interop::render>(client_width)
                                        : static_cast<interop::render>(columns) * cell_width;
    const auto height = client_height > 0 ? static_cast<interop::render>(client_height)
                                          : static_cast<interop::render>(rows) * cell_height;
    const auto scrollbar_width = scrollbar::default_width * scale;
    const auto geometry = scrollbar::compute(width - scrollbar_width, 0.0f, scrollbar_width, height, state,
                                             scrollbar::track_inset * scale);
    if (!geometry.visible)
    {
        return;
    }
    const interop::render sample = 0.5f / static_cast<interop::render>(glyphs.atlas_size());
    const auto expand = visual.expand();
    const auto thumb_width =
        (scrollbar::thin_thumb_width + (scrollbar::expanded_thumb_width - scrollbar::thin_thumb_width) * expand) *
        scale;
    const auto thumb_x = width - scrollbar::thumb_right_margin * scale - thumb_width;
    // 滚动条颜色全部来自 color_scheme：轨道用 scrollbar_background，
    // 滑块与箭头用 scrollbar，和前景/背景的明暗无关。
    const auto track_color = scheme.scrollbar_background;
    const auto thumb_color = scheme.scrollbar;
    const auto pressed_arrow_color = scheme.scrollbar;
    detail::append_track(quads, width, scrollbar_width, height, sample, expand, track_color);
    detail::append_thumb(quads, glyphs, geometry, thumb_x, thumb_width, scale, atlas_scale, sample, thumb_color);
    if (expand > 0.01f)
    {
        detail::append_arrows(quads, glyphs, thumb_color, pressed_arrow_color, width, height, scale, atlas_scale,
                              expand, arrow_pressed);
    }
}

// Local-coordinate sprites for the two independent overlay surfaces. The track
// surface is bar_width x client_height; the thumb surface is the same size and
// starts at y=0. Moving the thumb is a DirectComposition offset, not a new
// Present.
inline void append_track_sprite(renderer_quad_cache &quads, renderer_glyph_cache &glyphs,
                                const config::color_scheme &scheme, bool alternate, const scrollbar::state &state,
                                interop::window_dimension client_height, unsigned dpi, interop::render atlas_scale,
                                const renderer_scrollbar_state &visual, int arrow_pressed)
{
    if (alternate || state.visible_rows == 0 || state.total_rows <= state.visible_rows)
    {
        return;
    }
    const interop::render scale = interop::dpi_scale(dpi);
    const auto bar_width = scrollbar::default_width * scale;
    const auto height = static_cast<interop::render>(client_height);
    const auto sample = 0.5f / static_cast<interop::render>(glyphs.atlas_size());
    const auto expand = visual.expand();
    detail::append_track(quads, bar_width, bar_width, height, sample, expand, scheme.scrollbar_background);
    if (expand > 0.01f)
    {
        detail::append_arrows(quads, glyphs, scheme.scrollbar, scheme.scrollbar, bar_width, height, scale, atlas_scale,
                              expand, arrow_pressed);
    }
}

inline void append_thumb_sprite(renderer_quad_cache &quads, renderer_glyph_cache &glyphs,
                                const config::color_scheme &scheme, bool alternate, const scrollbar::state &state,
                                interop::window_dimension client_height, unsigned dpi, interop::render atlas_scale,
                                const renderer_scrollbar_state &visual)
{
    if (alternate || state.visible_rows == 0 || state.total_rows <= state.visible_rows)
    {
        return;
    }
    const interop::render scale = interop::dpi_scale(dpi);
    const auto bar_width = scrollbar::default_width * scale;
    const auto height = static_cast<interop::render>(client_height);
    const auto geometry = scrollbar::compute(0.0f, 0.0f, bar_width, height, state, scrollbar::track_inset * scale);
    if (!geometry.visible)
    {
        return;
    }
    const auto sample = 0.5f / static_cast<interop::render>(glyphs.atlas_size());
    const auto expand = visual.expand();
    const auto thumb_width =
        (scrollbar::thin_thumb_width + (scrollbar::expanded_thumb_width - scrollbar::thin_thumb_width) * expand) *
        scale;
    const auto thumb_x = bar_width - scrollbar::thumb_right_margin * scale - thumb_width;
    auto local_geometry = geometry;
    local_geometry.thumb_y = 0.0f;
    detail::append_thumb(quads, glyphs, local_geometry, thumb_x, thumb_width, scale, atlas_scale, sample,
                         scheme.scrollbar);
}

} // namespace corehost::window::renderer_scrollbar

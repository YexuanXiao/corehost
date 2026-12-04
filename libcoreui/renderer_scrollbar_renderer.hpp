#pragma once

#include "console_theme.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "renderer_quad_utils.hpp"
#include "renderer_scrollbar_state.hpp"
#include "scrollbar.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace corehost::window::renderer_scrollbar
{
namespace detail
{
inline void append_track(renderer_quad_cache &quads, float width, float scrollbar_width, float height, float sample,
                         float expand)
{
    if (expand == 0.0f)
    {
        return;
    }
    quads.add_text_line(width - scrollbar_width, 0.0f, scrollbar_width, height, config::console_color{255, 255, 255},
                        sample, scrollbar::track_alpha * expand);
}

inline void append_thumb(renderer_quad_cache &quads, renderer_glyph_cache &glyphs, const scrollbar::geometry &geometry,
                         float thumb_x, float thumb_width, float scale, float atlas_scale, float sample)
{
    static const auto thumb_mask = quad_utils::make_thumb_mask();
    const auto *thumb_region =
        glyphs.find_mask(scrollbar::thumb_mask_key, scrollbar::mask_size, scrollbar::mask_size, thumb_mask);
    const auto thumb_color = config::console_color{255, 255, 255};
    if (thumb_region == nullptr)
    {
        quads.add_text_line(thumb_x, geometry.thumb_y, thumb_width, geometry.thumb_height, thumb_color, sample,
                            scrollbar::thumb_alpha);
        return;
    }
    const auto cap =
        std::min(scrollbar::expanded_thumb_width * scrollbar::thumb_cap_ratio * scale, geometry.thumb_height * 0.5f);
    const auto u0 = static_cast<float>(thumb_region->x) * atlas_scale;
    const auto u1 = static_cast<float>(thumb_region->x + scrollbar::mask_size) * atlas_scale;
    const auto v0 = static_cast<float>(thumb_region->y) * atlas_scale;
    const auto v1 = static_cast<float>(thumb_region->y + scrollbar::mask_size) * atlas_scale;
    const auto vm = static_cast<float>(thumb_region->y + scrollbar::mask_size / 2) * atlas_scale;
    quads.add_text_mask(thumb_x, geometry.thumb_y, thumb_width, cap, u0, v0, u1, vm, thumb_color,
                        scrollbar::thumb_alpha);
    quads.add_text_mask(thumb_x, geometry.thumb_y + cap, thumb_width,
                        std::max(0.0f, geometry.thumb_height - cap * 2.0f), u0, vm, u1, vm, thumb_color,
                        scrollbar::thumb_alpha);
    quads.add_text_mask(thumb_x, geometry.thumb_y + geometry.thumb_height - cap, thumb_width, cap, u0, vm, u1, v1,
                        thumb_color, scrollbar::thumb_alpha);
}

inline void append_arrows(renderer_quad_cache &quads, renderer_glyph_cache &glyphs,
                          const config::console_palette &palette, float width, float height, float scale,
                          float atlas_scale, float expand, int arrow_pressed)
{
    static const auto up_mask = quad_utils::make_arrow_mask(false);
    static const auto down_mask = quad_utils::make_arrow_mask(true);
    const auto arrow_center = width - scrollbar::arrow_center_from_right * scale;
    const auto arrow_width = scrollbar::arrow_visual_width * scale;
    const auto arrow_height = scrollbar::arrow_visual_height * scale;
    const auto arrow_margin = scrollbar::arrow_visual_margin * scale;
    const auto background = palette.default_background;
    const bool dark_theme = (static_cast<unsigned>(background.r) + background.g + background.b) / 3 < 128;
    const config::console_color arrow_color =
        dark_theme ? config::console_color{255, 255, 255} : palette.default_foreground;
    const config::console_color pressed_arrow_color =
        dark_theme ? config::console_color{0x63, 0x63, 0x63}
                   : blend_color(arrow_color, config::console_color{255, 255, 255}, 0.5f);
    const auto *up =
        glyphs.find_mask(scrollbar::arrow_up_mask_key, scrollbar::mask_size, scrollbar::mask_size, up_mask);
    const auto *down =
        glyphs.find_mask(scrollbar::arrow_down_mask_key, scrollbar::mask_size, scrollbar::mask_size, down_mask);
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
        const auto u0 = static_cast<float>(region->x) * atlas_scale;
        const auto v0 = static_cast<float>(region->y) * atlas_scale;
        const auto base_y = i == 0 ? arrow_margin : height - arrow_margin - arrow_height;
        const auto draw_y = base_y + (arrow_height - draw_height) * 0.5f;
        const auto color = pressed ? pressed_arrow_color : arrow_color;
        quads.add_text_mask(std::round(arrow_center - draw_width * 0.5f), std::round(draw_y), draw_width, draw_height,
                            u0, v0, static_cast<float>(region->x + scrollbar::mask_size) * atlas_scale,
                            static_cast<float>(region->y + scrollbar::mask_size) * atlas_scale, color,
                            pressed ? 1.0f : scrollbar::thumb_alpha * expand);
    }
}
} // namespace detail

inline void append(renderer_quad_cache &quads, renderer_glyph_cache &glyphs, const config::console_palette &palette,
                   bool alternate, const scrollbar::state &state, float client_width, float client_height,
                   std::size_t columns, std::size_t rows, float cell_width, float cell_height, unsigned dpi,
                   float atlas_scale, const renderer_scrollbar_state &visual, int arrow_pressed)
{
    if (alternate || state.visible_rows == 0 || state.total_rows <= state.visible_rows)
    {
        return;
    }
    const auto scale = static_cast<float>(dpi) / 96.0f;
    const auto width = client_width > 0.0f ? client_width : static_cast<float>(columns) * cell_width;
    const auto height = client_height > 0.0f ? client_height : static_cast<float>(rows) * cell_height;
    const auto scrollbar_width = scrollbar::default_width * scale;
    const auto geometry = scrollbar::compute(width - scrollbar_width, 0.0f, scrollbar_width, height, state,
                                             scrollbar::track_inset * scale);
    if (!geometry.visible)
    {
        return;
    }
    const auto sample = 0.5f / static_cast<float>(glyphs.atlas_size());
    const auto expand = visual.expand();
    const auto thumb_width =
        (scrollbar::thin_thumb_width + (scrollbar::expanded_thumb_width - scrollbar::thin_thumb_width) * expand) *
        scale;
    const auto thumb_x = width - scrollbar::thumb_right_margin * scale - thumb_width;
    detail::append_track(quads, width, scrollbar_width, height, sample, expand);
    detail::append_thumb(quads, glyphs, geometry, thumb_x, thumb_width, scale, atlas_scale, sample);
    if (expand > 0.01f)
    {
        detail::append_arrows(quads, glyphs, palette, width, height, scale, atlas_scale, expand, arrow_pressed);
    }
}
} // namespace corehost::window::renderer_scrollbar

#pragma once

#include "libconfig/config.hpp"
#include "console_theme.hpp"
#include "renderer_quad_cache.hpp"
#include "renderer_quad_utils.hpp"
#include "libscreen/screen_buffer.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <span>

namespace corehost::window::overlay
{
inline void append_cursor_quad(renderer_quad_cache &quads, screen::coord position,
                               const corehost::console::cursor_state &appearance, const config::cursor_config &config,
                               std::span<const screen::cell> cells, const screen::style_table &styles,
                               interop::column_count columns, interop::row_count rows, interop::render cell_width,
                               interop::render cell_height, const config::color_scheme &scheme,
                               const config::console_palette &palette, interop::render atlas_size)
{
    const interop::render cell_left = static_cast<interop::render>(position.x) * cell_width;
    const interop::render cell_top = static_cast<interop::render>(position.y) * cell_height;
    interop::render cursor_left = cell_left;
    interop::render cursor_top = cell_top;
    interop::render cursor_width = cell_width;
    interop::render cursor_height = cell_height;
    // profile 非 automatic 时覆盖运行期形状（DECSCUSR 设的），否则沿用运行期。
    const auto shape = config::resolve_cursor_shape(
        config.style, config::resolve_cursor_shape(appearance.style, config::cursor_shape::block));
    switch (shape)
    {
    case config::cursor_shape::underline:
        cursor_height = std::max(1.0f, cell_height * static_cast<interop::render>(appearance.size) / 100.0f);
        cursor_top = cell_top + cell_height - cursor_height;
        break;
    case config::cursor_shape::beam:
        cursor_width = std::max(1.0f, static_cast<interop::render>(std::floor(
                                          cell_width * static_cast<interop::render>(appearance.size) / 200.0f)));
        break;
    case config::cursor_shape::block:
    default:
        break;
    }

    const interop::render sample = 0.5f / atlas_size;
    config::console_color cursor_color = scheme.cursor;
    assert(position.x >= 0 && position.y >= 0);
    if (position.x >= 0 && position.y >= 0 && position.x < static_cast<std::int32_t>(columns) &&
        position.y < static_cast<std::int32_t>(rows))
    {
        cursor_color = foreground_color(
            styles.at(
                cells[static_cast<std::size_t>(position.y) * columns + static_cast<std::size_t>(position.x)].style()),
            palette);
    }

    d3d12ui::text_quad cursor_quad{
        .x = cursor_left,
        .y = cursor_top,
        .width = cursor_width,
        .height = cursor_height,
        .u0 = sample,
        .v0 = sample,
        .u1 = sample,
        .v1 = sample,
    };
    quad_utils::set_tint(cursor_quad, cursor_color);
    quads.append_text(cursor_quad);
}
} // namespace corehost::window::overlay

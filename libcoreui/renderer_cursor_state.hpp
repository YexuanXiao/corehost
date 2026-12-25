#pragma once

#include "console_theme.hpp"
#include "renderer_frame_state.hpp"
#include "renderer_content_window.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "renderer_quad_utils.hpp"
#include "renderer_row_cache.hpp"
#include "renderer_view.hpp"
#include "libconfig/config.hpp"
#include "libinterop/render_geometry.hpp"
#include "libinterop/window_geometry_calculations.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>

namespace corehost::window
{

// Owns cursor visibility, the last painted virtual row and the existing
// cursor_quads_ container. It returns damage rows to the worker and never
// writes content damage itself.
class renderer_cursor_state
{
  public:
    void clear() noexcept
    {
        visible_ = false;
        slot_ = 0;
        quads_.clear();
    }

    [[nodiscard]] bool visible() const noexcept
    {
        return visible_;
    }

    [[nodiscard]] const renderer_quad_cache &quads() const noexcept
    {
        return quads_;
    }

    void update_on_frame(const renderer_view &view, const renderer_frame_state &frame_state,
                         interop::scroll_render scroll_pixels, const renderer_content_window &window,
                         bool cursor_changed, bool cursor_blink_changed, bool composition_changed,
                         bool composition_active, bool &damage_full, bool &old_row_valid, interop::row_count &old_row,
                         bool &new_row_valid, interop::row_count &new_row, bool &composition_old_valid,
                         interop::row_count &composition_old_row, bool &composition_new_valid,
                         interop::row_count &composition_new_row)
    {
        damage_full = false;
        old_row_valid = false;
        new_row_valid = false;
        composition_old_valid = false;
        composition_new_valid = false;

        const auto rows = window.window_rows();
        const auto top = window.window_top();
        const auto history = view.history_size();
        const auto cursor_virtual_row = static_cast<interop::virtual_row_index>(
            history + static_cast<interop::virtual_row_index>(std::max(0, frame_state.cursor_position().y)));
        const auto &appearance = frame_state.cursor_appearance();
        const bool cursor_on = appearance.visible && frame_state.focused() && scroll_pixels == 0.0 &&
                               !composition_active && (appearance.blinking ? frame_state.blink_on() : true);
        const bool visible_now = cursor_on && cursor_virtual_row >= top && cursor_virtual_row - top < rows;
        const bool was_visible = visible_;
        const bool visibility_changed = visible_now != was_visible;
        if ((cursor_changed || cursor_blink_changed || visibility_changed) && (was_visible || visible_now))
        {
            if (was_visible && slot_ < rows)
            {
                old_row_valid = true;
                old_row = slot_;
            }
            if (visible_now)
            {
                new_row_valid = true;
                new_row = window.slot_for_virtual(cursor_virtual_row);
            }
            if (!old_row_valid && !new_row_valid)
            {
                damage_full = true;
            }
        }
        if (composition_changed)
        {
            include_composition_position(frame_state.previous_cursor_position(), history, top, rows, window,
                                         composition_old_valid, composition_old_row);
            include_composition_position(frame_state.cursor_position(), history, top, rows, window,
                                         composition_new_valid, composition_new_row);
        }
        visible_ = visible_now;
        if (visible_now)
        {
            slot_ = window.slot_for_virtual(cursor_virtual_row);
        }
    }

    void build_quads(const renderer_frame_state &frame_state, const renderer_content_window &window,
                     interop::column_count content_columns, const renderer_row_cache &rows,
                     const renderer_glyph_cache &glyphs, const config::corehost_config &config,
                     const config::color_scheme &scheme, const uitext::cell_metrics &metrics)
    {
        quads_.clear();
        if (!visible_)
        {
            return;
        }
        const auto content_rows = window.window_rows();
        assert(content_rows != 0);
        assert(slot_ < content_rows);
        const screen::coord position{frame_state.cursor_position().x, static_cast<int>(slot_)};
        append_cursor_quad(position, frame_state.cursor_appearance(), config, rows, rows.styles(), content_columns,
                           content_rows, metrics.advance,
                           interop::cell_line_height(metrics.ascent, metrics.descent, metrics.line_gap), scheme,
                           scheme.palette, static_cast<interop::render>(glyphs.atlas_size()));
    }

  private:
    static void include_composition_position(screen::coord position, std::size_t history,
                                             interop::virtual_row_index top, interop::row_count rows,
                                             const renderer_content_window &window, bool &valid,
                                             interop::row_count &row) noexcept
    {
        const auto virtual_row = static_cast<interop::virtual_row_index>(
            history + static_cast<interop::virtual_row_index>(std::max(0, position.y)));
        if (virtual_row >= top && virtual_row - top < rows)
        {
            valid = true;
            row = window.slot_for_virtual(virtual_row);
        }
    }

    void append_cursor_quad(screen::coord position, const corehost::console::cursor_state &appearance,
                            const config::corehost_config &config, const renderer_row_cache &row_cache,
                            const screen::style_table &styles, interop::column_count columns, interop::row_count rows,
                            interop::render cell_width, interop::render cell_height, const config::color_scheme &scheme,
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
            config.cursor.style, config::resolve_cursor_shape(appearance.style, config::cursor_shape::block));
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
            cursor_color = foreground_color(styles.at(row_cache
                                                          .cell_at(static_cast<interop::column_count>(position.x),
                                                                   static_cast<interop::row_count>(position.y))
                                                          .style()),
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
        quads_.append_text(cursor_quad);
    }

    bool visible_{};
    interop::row_count slot_{};
    renderer_quad_cache quads_;
};
} // namespace corehost::window

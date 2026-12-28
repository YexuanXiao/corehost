#pragma once

#include "renderer_frame_state.hpp"
#include "renderer_composition_state.hpp"
#include "renderer_content_damage.hpp"
#include "renderer_content_window.hpp"
#include "renderer_cursor_state.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_grid_painter.hpp"
#include "renderer_presenter.hpp"
#include "renderer_quad_cache.hpp"
#include "renderer_row_cache.hpp"
#include "renderer_row_quad_cache.hpp"
#include "renderer_view.hpp"
#include "libconfig/config.hpp"
#include "utility/log.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>

namespace corehost::window
{
// Owns the content row/content quad caches, content surface visibility,
// transient row results, glyph generation and content blink state. It reads
// external state and updates only its own state; content damage is never
// cleared here (the worker aggregates that result).
class renderer_content_painter
{
  public:
    void clear() noexcept
    {
        row_quads_.reset(0);
        content_quads_.clear();
        glyph_scalar_generation_ = 0;
        glyph_color_generation_ = 0;
        configured_ = false;
        surface_valid_ = false;
        visible_ = false;
        has_blinking_text_ = false;
        configured_extent_ = {};
        configured_bar_width_ = 0;
        configured_client_ = {};
    }

    // The D3D content surface was released. Keep the CPU quads and geometry,
    // but force the next update_on_surface() to recreate the GPU surface.
    void invalidate_gpu_surface() noexcept
    {
        surface_valid_ = false;
        visible_ = false;
    }

    [[nodiscard]] const renderer_quad_cache &content_quads() const noexcept
    {
        return content_quads_;
    }

    [[nodiscard]] bool configured() const noexcept
    {
        return configured_;
    }

    [[nodiscard]] bool visible() const noexcept
    {
        return visible_;
    }

    [[nodiscard]] interop::window_extent configured_extent() const noexcept
    {
        return configured_extent_;
    }

    [[nodiscard]] bool has_blinking_text() const noexcept
    {
        return has_blinking_text_;
    }

    d3d12ui::device_result update_on_surface(renderer_presenter &presenter, interop::window_extent client,
                                             interop::window_extent content_extent, unsigned bar_width,
                                             bool &surface_changed, bool &client_changed)
    {
        surface_changed = false;
        client_changed = false;
        if (configured_ && surface_valid_ && content_extent == configured_extent_ && bar_width == configured_bar_width_)
        {
            if (client != configured_client_)
            {
                presenter.update_client_extent(client);
                configured_client_ = client;
                client_changed = true;
            }
            return d3d12ui::device_result::success;
        }
        if (const auto result = presenter.configure_content(client, content_extent, bar_width);
            result != d3d12ui::device_result::success)
        {
            return result;
        }
        configured_extent_ = content_extent;
        configured_bar_width_ = bar_width;
        configured_client_ = client;
        configured_ = true;
        surface_valid_ = true;
        visible_ = false;
        surface_changed = true;
        return d3d12ui::device_result::success;
    }

    d3d12ui::device_result present_on_frame(renderer_presenter &presenter, renderer_glyph_cache &glyphs,
                                            const renderer_cursor_state &cursor, const renderer_content_damage &damage,
                                            bool paint_full, bool paint_partial)
    {
        if (!configured_)
        {
            return d3d12ui::device_result::failed;
        }
        if (!paint_full && !paint_partial)
        {
            return d3d12ui::device_result::success;
        }
        if (paint_full)
        {
            const auto result =
                presenter.present_content(glyphs, content_quads_, cursor.quads(), {}, configured_extent_);
            if (result == d3d12ui::device_result::success)
            {
                visible_ = true;
            }
            return result;
        }
        return presenter.present_content(glyphs, content_quads_, cursor.quads(), damage.row_bands(),
                                         configured_extent_);
    }

    [[nodiscard]] d3d12ui::content_view_state make_content_view(const renderer_content_window &window,
                                                                interop::window_extent client) const noexcept
    {
        assert(window.window_rows() != 0);
        return d3d12ui::content_view_state{
            .visible = visible_,
            .rows = window.window_rows(),
            .row_height = static_cast<interop::render>(window.row_height()),
            .start_slot = window.start_slot(),
            .offset_px = window.offset_px(),
            .client_extent = client,
            .surface_height = static_cast<interop::render>(window.surface_height_px()),
        };
    }

    // Builds the row/content quads for a full or partial content update.
    // paint_full/paint_partial are the caller's final aggregation decision.
    void update_on_frame(renderer_view &view, const renderer_frame_state &frame_state,
                         const renderer_composition_state &composition, const renderer_content_window &window,
                         const renderer_content_damage &damage, renderer_row_cache &row_cache,
                         renderer_grid_painter &grid_painter, renderer_glyph_cache &glyphs,
                         const config::corehost_config &config, const config::color_scheme &scheme,
                         renderer_presenter &presenter, const uitext::cell_metrics &metrics, bool &paint_full,
                         bool &paint_partial)
    {
        paint_full = false;
        paint_partial = false;
        const auto columns = view.width();
        const auto rows = window.window_rows();
        const auto scalar_generation = glyphs.scalar_cache_generation();
        const auto color_generation = glyphs.color_generation();
        const bool glyph_reset = glyphs.needs_reset() || scalar_generation != glyph_scalar_generation_ ||
                                 color_generation != glyph_color_generation_;
        paint_full = damage.full() || glyph_reset;
        paint_partial = !paint_full && damage.partial();
        if (!paint_full && !paint_partial)
        {
            return;
        }

        if (paint_full)
        {
            glyphs.set_shared_capacity(static_cast<interop::cell_count>(columns) * rows * 2);
            glyph_scalar_generation_ = scalar_generation;
            glyph_color_generation_ = color_generation;
            row_cache.update_on_frame(view, window.window_top(), rows, 0, rows, window.slot_shift());
        }
        else
        {
            assert(damage.partial() && !damage.ranges().empty());
            for (const auto &[begin, end] : damage.ranges())
            {
                row_cache.update_on_frame(view, window.window_top(), rows, begin, end, window.slot_shift());
            }
        }

        const auto frame = make_grid_frame(view, frame_state, composition, window, columns, metrics);
        grid_painter.begin_frame(config, scheme, view, row_cache, glyphs, presenter, frame, paint_full && glyph_reset);

        bool any_blinking = false;
        if (paint_full)
        {
            row_quads_.reset(rows);
            any_blinking = paint_rows(0, rows, view, row_cache, grid_painter, glyphs, config, scheme, presenter);
            row_quads_.compose(content_quads_);
        }
        else
        {
            assert(row_quads_.size() == rows);
            for (const auto &[begin, end] : damage.ranges())
            {
                any_blinking |=
                    paint_rows(begin, end, view, row_cache, grid_painter, glyphs, config, scheme, presenter);
            }
            row_quads_.compose_ranges(content_quads_, damage.ranges());
        }

        if (paint_full)
        {
            has_blinking_text_ = any_blinking;
        }
        else if (any_blinking)
        {
            has_blinking_text_ = true;
        }

        if (paint_partial)
        {
            mark_unpainted_images(view, window, columns, row_cache, glyphs, config, damage.ranges());
        }
        LOG2("content paint full=%d rows=%u ranges=%u transient=%u window_top=%u start_slot=%u offset_px=%d",
             paint_full ? 1 : 0, static_cast<unsigned>(rows), static_cast<unsigned>(damage.ranges().size()),
             static_cast<unsigned>(grid_painter.transient_rows().size()), static_cast<unsigned>(window.window_top()),
             static_cast<unsigned>(window.start_slot()), static_cast<int>(window.offset_px()));
    }

  private:
    [[nodiscard]] renderer_grid_painter::frame make_grid_frame(const renderer_view &view,
                                                               const renderer_frame_state &frame_state,
                                                               const renderer_composition_state &composition,
                                                               const renderer_content_window &window,
                                                               interop::column_count columns,
                                                               const uitext::cell_metrics &metrics) const noexcept
    {
        const auto rows = window.window_rows();
        const auto top = window.window_top();
        const auto composition_position = view.cursor_position();
        const auto composition_virtual = static_cast<interop::virtual_row_index>(
            view.history_size() + static_cast<interop::virtual_row_index>(std::max(0, composition_position.y)));
        const bool composition_in_window = composition_virtual >= top && composition_virtual - top < rows;
        return renderer_grid_painter::frame{
            .columns = columns,
            .rows = rows,
            .window_top_row = top,
            .window_start_slot = window.start_slot(),
            .composition = composition.text(),
            .composition_columns = composition.columns(),
            .composition_x = interop::to_column_count(composition_position.x),
            .composition_y = composition_in_window ? window.slot_for_virtual(composition_virtual)
                                                   : std::numeric_limits<interop::row_count>::max(),
            .text_blink_on = frame_state.text_blink_on(),
            .metrics = metrics,
        };
    }

    bool paint_rows(interop::row_count begin, interop::row_count end, const renderer_view &view,
                    const renderer_row_cache &rows, renderer_grid_painter &grid_painter, renderer_glyph_cache &glyphs,
                    const config::corehost_config &config, const config::color_scheme &scheme,
                    renderer_presenter &presenter)
    {
        assert(begin < end && end <= row_quads_.size());
        bool any_blinking = false;
        for (interop::row_count y = begin; y < end; ++y)
        {
            any_blinking |=
                grid_painter.paint_row(config, scheme, view, rows, glyphs, presenter, row_quads_.prepare(y), y);
        }
        return any_blinking;
    }

    // The grid painter marks images in rows it paints. A partial content frame
    // must also preserve image visibility for rows outside the damage ranges;
    // a full content frame paints every row, so no extra scan is needed.
    void mark_unpainted_images(const renderer_view &view, const renderer_content_window &window,
                               interop::column_count columns, const renderer_row_cache &rows,
                               renderer_glyph_cache &glyphs, const config::corehost_config &config,
                               std::span<const std::pair<interop::row_count, interop::row_count>> painted_ranges)
    {
        if (!config.graphics.sixel)
        {
            return;
        }
        const auto content_rows = window.window_rows();
        interop::row_count range_index = 0;
        for (interop::row_count y = 0; y < content_rows; ++y)
        {
            while (range_index < painted_ranges.size() && y >= painted_ranges[range_index].second)
            {
                ++range_index;
            }
            if (range_index < painted_ranges.size() && y >= painted_ranges[range_index].first)
            {
                continue;
            }
            for (interop::column_count x = 0; x < columns; ++x)
            {
                const auto &value = rows.cell_at(x, y);
                if (!value.has_image())
                {
                    continue;
                }
                const auto *fragment = view.image_of(value);
                if (fragment != nullptr)
                {
                    glyphs.mark_image_visible(fragment->image_id);
                }
            }
        }
    }

    renderer_row_quad_cache row_quads_;
    renderer_quad_cache content_quads_;
    std::uint64_t glyph_scalar_generation_{};
    std::uint64_t glyph_color_generation_{};
    interop::window_extent configured_extent_{};
    interop::window_extent configured_client_{};
    unsigned configured_bar_width_{};
    bool configured_{};
    bool surface_valid_{};
    bool visible_{};
    bool has_blinking_text_{};
};
} // namespace corehost::window

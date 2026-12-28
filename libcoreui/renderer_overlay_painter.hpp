#pragma once

#include "console_theme.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_presenter.hpp"
#include "renderer_quad_cache.hpp"
#include "renderer_view.hpp"
#include "renderer_scrollbar_renderer.hpp"
#include "renderer_scrollbar_state.hpp"
#include "window_scroll_snapshot.hpp"
#include "libinterop/window_geometry_calculations.hpp"
#include "libconfig/config.hpp"
#include "utility/log.hpp"

#include <cstddef>

namespace corehost::window
{
// Owns the existing overlay track/thumb quad caches. It only reads
// scroll/scrollbar state and updates its own quads.
class renderer_overlay_painter
{
  public:
    // The overlay GPU surfaces were recreated or released. Drop the CPU quads
    // and force the next frame to rebuild and present the overlay even when
    // scrollbar visual state and content geometry did not change.
    void invalidate_gpu_surface() noexcept
    {
        track_quads_.clear();
        thumb_quads_.clear();
        gpu_surface_invalidated_ = true;
    }

    // Returns true when the caller must present the overlay.
    bool update_on_frame(const renderer_view &view, const window_scroll_snapshot &scroll,
                         const renderer_scrollbar_state &scrollbar, renderer_glyph_cache &glyphs,
                         const config::color_scheme &scheme, interop::window_extent client, UINT dpi,
                         interop::row_count visible_rows, bool content_geometry_changed)
    {
        const bool needs = scrollbar.visual_changed() || content_geometry_changed || gpu_surface_invalidated_;
        if (!needs)
        {
            return false;
        }
        if (scrollbar.visible())
        {
            const auto total = interop::scroll_total_rows(scroll.history, visible_rows);
            const auto top = std::max(0.0, interop::scroll_view_top(scroll.history, scroll.pixels, scroll.row_height));
            const scrollbar::state state{total, interop::to_row_count(visible_rows), top};
            track_quads_.clear();
            thumb_quads_.clear();
            const auto atlas_scale = 1.0f / static_cast<float>(glyphs.atlas_size());
            renderer_scrollbar::append_track_sprite(track_quads_, glyphs, scheme, view.alternate_active(), state,
                                                    client.height, dpi, atlas_scale, scrollbar, scroll.arrow_pressed);
            renderer_scrollbar::append_thumb_sprite(thumb_quads_, glyphs, scheme, view.alternate_active(), state,
                                                    client.height, dpi, atlas_scale, scrollbar);
            LOG2("overlay quads track=%u thumb=%u", static_cast<unsigned>(track_quads_.text_count()),
                 static_cast<unsigned>(thumb_quads_.text_count()));
        }
        else
        {
            track_quads_.clear();
            thumb_quads_.clear();
        }
        return true;
    }

    d3d12ui::device_result present_on_frame(renderer_presenter &presenter, renderer_glyph_cache &glyphs,
                                            const renderer_view &view, const window_scroll_snapshot &scroll,
                                            const renderer_scrollbar_state &scrollbar,
                                            const config::color_scheme &scheme, interop::window_extent client, UINT dpi,
                                            interop::row_count visible_rows, bool content_geometry_changed,
                                            const d3d12ui::content_view_state &content_view)
    {
        if (update_on_frame(view, scroll, scrollbar, glyphs, scheme, client, dpi, visible_rows,
                            content_geometry_changed))
        {
            if (const auto overlay_result =
                    presenter.present_overlay(true, glyphs, track_quads_, scrollbar.overlay_extent());
                overlay_result != d3d12ui::device_result::success)
            {
                return overlay_result;
            }
            if (const auto overlay_result =
                    presenter.present_overlay(false, glyphs, thumb_quads_, scrollbar.overlay_extent());
                overlay_result != d3d12ui::device_result::success)
            {
                return overlay_result;
            }
            gpu_surface_invalidated_ = false;
        }
        presenter.update_composition(content_view, scrollbar.thumb_y(), scrollbar.visible());
        return d3d12ui::device_result::success;
    }

  private:
    renderer_quad_cache track_quads_;
    renderer_quad_cache thumb_quads_;
    bool gpu_surface_invalidated_{};
};
} // namespace corehost::window

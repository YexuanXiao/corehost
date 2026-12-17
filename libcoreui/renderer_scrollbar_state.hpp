#pragma once

#include "libinterop/dpi.hpp"
#include "libinterop/render_geometry.hpp"
#include "libscrollbar/scrollbar.hpp"

#include <Windows.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace corehost::window
{
// Owns all scrollbar presentation state: hover/expand animation, visible,
// thumb geometry, bar width, overlay extent and visual/geometry change flags.
// External viewport/scroll values are supplied as individual parameters.
class renderer_scrollbar_state
{
  public:
    void clear() noexcept
    {
        hovered_ = false;
        visible_ = false;
        animation_active_ = false;
        expand_ = 0.0f;
        thumb_y_ = 0.0f;
        thumb_height_ = 0.0f;
        bar_width_ = 0;
        overlay_extent_ = {};
        geometry_changed_ = false;
        visual_changed_ = false;
    }

    [[nodiscard]] bool hovered() const noexcept
    {
        return hovered_;
    }

    [[nodiscard]] bool animate_expand(bool reduce_motion, interop::animation_frame_count frames) noexcept
    {
        const auto target = hovered_ ? 1.0f : 0.0f;
        if (reduce_motion)
        {
            expand_ = target;
            animation_active_ = false;
            return false;
        }
        if (expand_ == target)
        {
            animation_active_ = false;
            return false;
        }
        const auto step = 1.0f / static_cast<interop::render>(std::max<interop::animation_frame_count>(1, frames));
        expand_ = target > expand_ ? std::min(target, expand_ + step) : std::max(target, expand_ - step);
        animation_active_ = true;
        return true;
    }

    [[nodiscard]] bool animation_active() const noexcept
    {
        return animation_active_;
    }

    [[nodiscard]] interop::render expand() const noexcept
    {
        return expand_;
    }

    void update_on_frame(bool alternate_active, bool hovered, bool reduce_motion,
                         interop::animation_frame_count expand_frames, interop::window_extent client, UINT dpi,
                         interop::virtual_row_count total_rows, interop::row_count visible_rows,
                         interop::scroll_render top_row, bool arrow_refresh_requested) noexcept
    {
        geometry_changed_ = false;
        const auto scale = interop::dpi_scale(dpi);
        const auto bar_width = static_cast<unsigned>(std::max(1.0f, std::round(scrollbar::default_width * scale)));
        const scrollbar::state scroll_state{total_rows, visible_rows, top_row};
        const auto geometry = scrollbar::compute(0.0f, 0.0f, static_cast<interop::render>(bar_width),
                                                 static_cast<interop::render>(client.height), scroll_state,
                                                 scrollbar::track_inset * scale);
        const bool visible = !alternate_active && geometry.visible;
        const auto thumb_height = visible ? geometry.thumb_height : 0.0f;
        if (visible != visible_ || thumb_height != thumb_height_ || bar_width != bar_width_ ||
            client.height != overlay_extent_.height || bar_width != overlay_extent_.width)
        {
            geometry_changed_ = true;
        }
        const bool hover_changed = hovered_ != hovered;
        hovered_ = hovered;
        const bool was_animating = animation_active_;
        const bool animating = animate_expand(reduce_motion, expand_frames);
        visible_ = visible;
        thumb_height_ = thumb_height;
        thumb_y_ = visible ? geometry.thumb_y : 0.0f;
        bar_width_ = bar_width;
        overlay_extent_ = interop::window_extent{static_cast<interop::window_dimension>(bar_width), client.height};
        visual_changed_ = arrow_refresh_requested || hover_changed || was_animating || animating || geometry_changed_;
    }

    [[nodiscard]] bool visible() const noexcept
    {
        return visible_;
    }

    [[nodiscard]] interop::render thumb_y() const noexcept
    {
        return thumb_y_;
    }

    [[nodiscard]] interop::render thumb_height() const noexcept
    {
        return thumb_height_;
    }

    [[nodiscard]] unsigned bar_width() const noexcept
    {
        return bar_width_;
    }

    [[nodiscard]] interop::window_extent overlay_extent() const noexcept
    {
        return overlay_extent_;
    }

    [[nodiscard]] bool geometry_changed() const noexcept
    {
        return geometry_changed_;
    }

    [[nodiscard]] bool visual_changed() const noexcept
    {
        return visual_changed_;
    }

    void clear_visual_change() noexcept
    {
        visual_changed_ = false;
    }

  private:
    bool hovered_{};
    bool visible_{};
    bool animation_active_{};
    interop::render expand_{};
    interop::render thumb_y_{};
    interop::render thumb_height_{};
    unsigned bar_width_{};
    interop::window_extent overlay_extent_{};
    bool geometry_changed_{};
    bool visual_changed_{};
};
} // namespace corehost::window

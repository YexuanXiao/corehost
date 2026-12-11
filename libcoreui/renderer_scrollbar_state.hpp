#pragma once

#include "libinterop/render_geometry.hpp"

#include <algorithm>
#include <cstddef>

namespace corehost::window
{
// Non-atomic visual state for the scrollbar. The owning renderer_scroll_state
// provides the atomic input state and scroll offset.
class renderer_scrollbar_state
{
  public:
    void set_hovered(bool hovered) noexcept
    {
        hovered_ = hovered;
    }

    [[nodiscard]] bool hovered() const noexcept
    {
        return hovered_;
    }

    [[nodiscard]] bool animate_expand(bool reduce_motion, std::size_t frames) noexcept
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
        const auto step = 1.0f / static_cast<interop::render>(std::max<std::size_t>(1, frames));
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

  private:
    bool hovered_{};
    bool animation_active_{};
    interop::render expand_{};
};
} // namespace corehost::window

#pragma once

#include "d3d12_composition_tree.hpp"
#include "d3d12_content_surface.hpp"
#include "d3d12_swapchain.hpp"
#include "libinterop/window_geometry.hpp"

#include <Windows.h>
#include <d3d12.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>

namespace corehost::d3d12ui
{
// Binds the window client, retained content surfaces, overlay sprites and the
// DirectComposition tree. A resize builds replacement surfaces in the inactive
// slot while the active scene keeps displaying the old content; the scene
// adopts the new swapchains only when the new content frame has been presented.
class d3d12_window_target final
{
  public:
    d3d12_window_target() = default;
    d3d12_window_target(const d3d12_window_target &) = delete;
    d3d12_window_target &operator=(const d3d12_window_target &) = delete;

    device_result initialize(HWND window, ID3D12Device *device, d3d12_command_queue &queue,
                             interop::window_extent client, interop::window_extent content, unsigned bar_width)
    {
        assert(window != nullptr && device != nullptr && client.width > 0 && client.height > 0);
        window_ = window;
        device_ = device;
        queue_ = &queue;
        return configure_active(client, content, bar_width);
    }

    // Builds the next content/overlay surfaces without touching the active
    // composition root. Repeated calls for the same size are idempotent.
    device_result begin_configure(interop::window_extent client, interop::window_extent content, unsigned bar_width)
    {
        assert(device_ != nullptr && queue_ != nullptr);
        assert(client.width > 0 && client.height > 0 && content.width > 0 && content.height > 0);
        if (!staging_ && client_extent_ == client && content_surfaces_[active_slot_].extent() == content &&
            bar_width_ == std::max(1U, bar_width))
        {
            return device_result::success;
        }
        if (staging_ && pending_client_extent_.width == client.width &&
            pending_client_extent_.height == client.height && pending_content_extent_.width == content.width &&
            pending_content_extent_.height == content.height && pending_bar_width_ == bar_width)
        {
            return device_result::success;
        }
        pending_slot_ = active_slot_ == 0 ? 1 : 0;
        reset_slot(pending_slot_);
        if (const auto result = content_surfaces_[pending_slot_].initialize(device_, *queue_, content);
            result != device_result::success)
        {
            return result;
        }
        const interop::window_extent overlay_extent{static_cast<interop::window_dimension>(bar_width), client.height};
        if (const auto result = track_surfaces_[pending_slot_].initialize(device_, *queue_, overlay_extent);
            result != device_result::success)
        {
            reset_slot(pending_slot_);
            return result;
        }
        if (const auto result = thumb_surfaces_[pending_slot_].initialize(device_, *queue_, overlay_extent);
            result != device_result::success)
        {
            reset_slot(pending_slot_);
            return result;
        }
        pending_client_extent_ = client;
        pending_content_extent_ = content;
        pending_bar_width_ = std::max(1U, bar_width);
        staging_ = true;
        adopted_ = false;
        return device_result::success;
    }

    [[nodiscard]] bool pending_configure() const noexcept
    {
        return staging_;
    }

    // Points the existing composition root at the staged swapchains. The caller
    // must update the content view and commit; the old scene remains visible
    // until that commit.
    void adopt_configure() noexcept
    {
        if (!staging_ || adopted_)
        {
            return;
        }
        const RECT clip{0, 0, static_cast<LONG>(pending_client_extent_.width),
                        static_cast<LONG>(pending_client_extent_.height)};
        composition_.adopt_swapchains(content_surfaces_[pending_slot_].swapchain_ptr(),
                                      track_surfaces_[pending_slot_].get(), thumb_surfaces_[pending_slot_].get(), clip,
                                      pending_bar_width_);
        adopted_ = true;
    }

    // Releases the previous slot after the composition commit.
    void finish_configure() noexcept
    {
        if (!staging_)
        {
            return;
        }
        assert(adopted_);
        const auto old_slot = active_slot_;
        active_slot_ = pending_slot_;
        client_extent_ = pending_client_extent_;
        bar_width_ = pending_bar_width_;
        reset_slot(old_slot);
        pending_slot_ = active_slot_ == 0 ? 1 : 0;
        pending_client_extent_ = {};
        pending_content_extent_ = {};
        pending_bar_width_ = 0;
        staging_ = false;
        adopted_ = false;
    }

    [[nodiscard]] d3d12_content_surface &content() noexcept
    {
        return content_surfaces_[staging_ ? pending_slot_ : active_slot_];
    }

    [[nodiscard]] d3d12_swapchain &track() noexcept
    {
        return track_surfaces_[staging_ ? pending_slot_ : active_slot_];
    }

    [[nodiscard]] d3d12_swapchain &thumb() noexcept
    {
        return thumb_surfaces_[staging_ ? pending_slot_ : active_slot_];
    }

    [[nodiscard]] d3d12_composition_tree &composition() noexcept
    {
        return composition_;
    }

    [[nodiscard]] interop::window_extent client_extent() const noexcept
    {
        return client_extent_;
    }

    [[nodiscard]] unsigned bar_width() const noexcept
    {
        return bar_width_;
    }

    void reset() noexcept
    {
        composition_.reset();
        reset_slot(0);
        reset_slot(1);
        active_slot_ = 0;
        pending_slot_ = 1;
        client_extent_ = {};
        pending_client_extent_ = {};
        pending_content_extent_ = {};
        bar_width_ = 0;
        pending_bar_width_ = 0;
        staging_ = false;
        adopted_ = false;
    }

  private:
    void reset_slot(std::size_t slot) noexcept
    {
        assert(slot < content_surfaces_.size());
        thumb_surfaces_[slot].reset();
        track_surfaces_[slot].reset();
        content_surfaces_[slot].reset();
    }

    device_result configure_active(interop::window_extent client, interop::window_extent content, unsigned bar_width)
    {
        reset();
        client_extent_ = client;
        bar_width_ = std::max(1U, bar_width);
        if (const auto result = content_surfaces_[0].initialize(device_, *queue_, content);
            result != device_result::success)
        {
            return result;
        }
        const interop::window_extent overlay_extent{static_cast<interop::window_dimension>(bar_width), client.height};
        if (const auto result = track_surfaces_[0].initialize(device_, *queue_, overlay_extent);
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = thumb_surfaces_[0].initialize(device_, *queue_, overlay_extent);
            result != device_result::success)
        {
            return result;
        }
        const RECT clip{0, 0, static_cast<LONG>(client.width), static_cast<LONG>(client.height)};
        if (const auto result = composition_.initialize(window_, content_surfaces_[0].swapchain_ptr(),
                                                        track_surfaces_[0].get(), thumb_surfaces_[0].get(), clip);
            result != device_result::success)
        {
            return result;
        }
        composition_.set_scrollbar_x(static_cast<float>(client.width) - static_cast<float>(bar_width_));
        composition_.commit();
        return device_result::success;
    }

    HWND window_{};
    ID3D12Device *device_{};
    d3d12_command_queue *queue_{};
    interop::window_extent client_extent_{};
    unsigned bar_width_{};
    std::array<d3d12_content_surface, 2> content_surfaces_{};
    std::array<d3d12_swapchain, 2> track_surfaces_{};
    std::array<d3d12_swapchain, 2> thumb_surfaces_{};
    d3d12_composition_tree composition_;
    interop::window_extent pending_client_extent_{};
    interop::window_extent pending_content_extent_{};
    unsigned pending_bar_width_{};
    std::size_t active_slot_{};
    std::size_t pending_slot_{1};
    bool staging_{};
    bool adopted_{};
};
} // namespace corehost::d3d12ui

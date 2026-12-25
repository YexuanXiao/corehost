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

    device_result initialize(HWND window, ID3D12Device &device, d3d12_command_queue &queue,
                             interop::window_extent client, interop::window_extent content, unsigned bar_width)
    {
        assert(window != nullptr && client.width > 0 && client.height > 0);
        return configure_active(window, device, queue, client, content, bar_width);
    }

    // Builds the next content/overlay surfaces without touching the active
    // composition root. Repeated calls for the same size are idempotent.
    device_result begin_configure(ID3D12Device &device, d3d12_command_queue &queue, interop::window_extent client,
                                  interop::window_extent content, unsigned bar_width)
    {
        assert(client.width > 0 && client.height > 0 && content.width > 0 && content.height > 0);
        assert(configure_phase_ != configure_phase::adopted);
        bar_width = std::max(1U, bar_width);
        const auto pending_slot = inactive_slot();
        if (configure_phase_ == configure_phase::active)
        {
            if (client_extent_ == client && content_surfaces_[active_slot_].extent() == content &&
                bar_width_ == bar_width)
            {
                return device_result::success;
            }
        }
        else if (pending_client_extent_ == client && content_surfaces_[pending_slot].extent() == content &&
                 pending_bar_width_ == bar_width)
        {
            return device_result::success;
        }
        reset_slot(pending_slot);
        if (const auto result = content_surfaces_[pending_slot].initialize(device, queue, content);
            result != device_result::success)
        {
            return result;
        }
        // Overlay targets follow the content row bucket, not the raw client
        // height. The composition clip still tracks the exact client extent,
        // so sub-row height changes do not rebuild the overlay surfaces.
        const interop::window_extent overlay_extent{static_cast<interop::window_dimension>(bar_width), content.height};
        if (const auto result = track_surfaces_[pending_slot].initialize(device, queue, overlay_extent);
            result != device_result::success)
        {
            reset_slot(pending_slot);
            return result;
        }
        if (const auto result = thumb_surfaces_[pending_slot].initialize(device, queue, overlay_extent);
            result != device_result::success)
        {
            reset_slot(pending_slot);
            return result;
        }
        pending_client_extent_ = client;
        pending_bar_width_ = bar_width;
        configure_phase_ = configure_phase::staged;
        return device_result::success;
    }

    // Updates the visible client extent without rebuilding the content or
    // overlay surfaces. This is used when the window changes inside the
    // current grid bucket; only the composition clip and scrollbar offset
    // move. A pending full configure keeps its staged content surface and
    // receives the new client extent for the adopt step.
    void update_client_extent(interop::window_extent client) noexcept
    {
        assert(client.width > 0 && client.height > 0);
        if (configure_phase_ != configure_phase::active)
        {
            pending_client_extent_ = client;
            return;
        }
        if (client_extent_ == client)
        {
            return;
        }
        client_extent_ = client;
        composition_.set_client_extent(RECT{0, 0, static_cast<LONG>(client.width), static_cast<LONG>(client.height)},
                                       bar_width_);
    }

    [[nodiscard]] bool pending_configure() const noexcept
    {
        return configure_phase_ != configure_phase::active;
    }

    // Points the existing composition root at the staged swapchains. The caller
    // must update the content view and commit; the old scene remains visible
    // until that commit.
    void adopt_configure() noexcept
    {
        if (configure_phase_ != configure_phase::staged)
        {
            return;
        }
        const auto pending_slot = inactive_slot();
        const RECT clip{0, 0, static_cast<LONG>(pending_client_extent_.width),
                        static_cast<LONG>(pending_client_extent_.height)};
        composition_.adopt_swapchains(content_surfaces_[pending_slot].swapchain_handle(),
                                      track_surfaces_[pending_slot].handle(), thumb_surfaces_[pending_slot].handle(),
                                      clip, pending_bar_width_);
        configure_phase_ = configure_phase::adopted;
    }

    // Releases the previous slot after the composition commit.
    void finish_configure() noexcept
    {
        if (configure_phase_ == configure_phase::active)
        {
            return;
        }
        assert(configure_phase_ == configure_phase::adopted);
        const auto old_slot = active_slot_;
        active_slot_ = inactive_slot();
        client_extent_ = pending_client_extent_;
        bar_width_ = pending_bar_width_;
        reset_slot(old_slot);
        pending_client_extent_ = {};
        pending_bar_width_ = 0;
        configure_phase_ = configure_phase::active;
    }

    [[nodiscard]] d3d12_content_surface &content() noexcept
    {
        return content_surfaces_[configure_phase_ != configure_phase::active ? inactive_slot() : active_slot_];
    }

    [[nodiscard]] d3d12_swapchain &track() noexcept
    {
        return track_surfaces_[configure_phase_ != configure_phase::active ? inactive_slot() : active_slot_];
    }

    [[nodiscard]] d3d12_swapchain &thumb() noexcept
    {
        return thumb_surfaces_[configure_phase_ != configure_phase::active ? inactive_slot() : active_slot_];
    }

    [[nodiscard]] d3d12_composition_tree &composition() noexcept
    {
        return composition_;
    }

    [[nodiscard]] const d3d12_composition_tree &composition() const noexcept
    {
        return composition_;
    }

    void reset() noexcept
    {
        composition_.reset();
        reset_slot(0);
        reset_slot(1);
        active_slot_ = 0;
        client_extent_ = {};
        pending_client_extent_ = {};
        bar_width_ = 0;
        pending_bar_width_ = 0;
        configure_phase_ = configure_phase::active;
    }

  private:
    enum class configure_phase
    {
        active,
        staged,
        adopted,
    };

    [[nodiscard]] std::size_t inactive_slot() const noexcept
    {
        assert(active_slot_ < content_surfaces_.size());
        return active_slot_ == 0 ? 1 : 0;
    }

    void reset_slot(std::size_t slot) noexcept
    {
        assert(slot < content_surfaces_.size());
        thumb_surfaces_[slot].reset();
        track_surfaces_[slot].reset();
        content_surfaces_[slot].reset();
    }

    device_result configure_active(HWND window, ID3D12Device &device, d3d12_command_queue &queue,
                                   interop::window_extent client, interop::window_extent content, unsigned bar_width)
    {
        assert(window != nullptr);
        bar_width = std::max(1U, bar_width);
        reset();
        client_extent_ = client;
        bar_width_ = bar_width;
        if (const auto result = content_surfaces_[0].initialize(device, queue, content);
            result != device_result::success)
        {
            return result;
        }
        const interop::window_extent overlay_extent{static_cast<interop::window_dimension>(bar_width), content.height};
        if (const auto result = track_surfaces_[0].initialize(device, queue, overlay_extent);
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = thumb_surfaces_[0].initialize(device, queue, overlay_extent);
            result != device_result::success)
        {
            return result;
        }
        const RECT clip{0, 0, static_cast<LONG>(client.width), static_cast<LONG>(client.height)};
        if (const auto result = composition_.initialize(window, content_surfaces_[0].swapchain_handle(),
                                                        track_surfaces_[0].handle(), thumb_surfaces_[0].handle(), clip);
            result != device_result::success)
        {
            return result;
        }
        composition_.set_scrollbar_x(static_cast<float>(client.width) - static_cast<float>(bar_width_));
        composition_.commit();
        return device_result::success;
    }

    interop::window_extent client_extent_{};
    unsigned bar_width_{};
    std::array<d3d12_content_surface, 2> content_surfaces_{};
    std::array<d3d12_swapchain, 2> track_surfaces_{};
    std::array<d3d12_swapchain, 2> thumb_surfaces_{};
    d3d12_composition_tree composition_;
    interop::window_extent pending_client_extent_{};
    unsigned pending_bar_width_{};
    std::size_t active_slot_{};
    configure_phase configure_phase_{configure_phase::active};
};
} // namespace corehost::d3d12ui

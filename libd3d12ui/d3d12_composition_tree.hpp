#pragma once

#include "d3d12_result.hpp"
#include "libinterop/cell_geometry.hpp"
#include "libinterop/render_geometry.hpp"
#include "libinterop/window_geometry.hpp"
#include "utility/log.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <dcomp.h>
#include <dxgi1_6.h>
#include <winrt/base.h>

#include <array>
#include <cassert>
#include <cmath>

namespace corehost::d3d12ui
{
// A ring-mapped content window can wrap at the texture boundary. It is shown
// by two content visuals referencing the same swapchain, each clipped to one
// contiguous segment of the ring.
struct content_view_state
{
    bool visible{};
    interop::row_count rows{};
    interop::render row_height{};
    interop::row_count start_slot{};
    interop::window_coordinate offset_px{};
    // The exact client extent participates in the composition cache. A sub-row
    // height change moves the root clip even when content rows do not change.
    interop::window_extent client_extent{};
    interop::render surface_height{};

    [[nodiscard]] bool shows_content() const noexcept
    {
        return visible && rows >= 2;
    }

    [[nodiscard]] bool operator==(const content_view_state &) const noexcept = default;
};

// Owns the DirectComposition scene for the terminal window. Content visibility
// is toggled with SetContent(nullptr)/SetContent(swapchain) rather than
// IDCompositionVisual3 opacity; this keeps the tree compatible with the base
// IDCompositionVisual interface and makes a content swap an atomic Commit.
class d3d12_composition_tree final
{
  public:
    d3d12_composition_tree() = default;
    d3d12_composition_tree(const d3d12_composition_tree &) = delete;
    d3d12_composition_tree &operator=(const d3d12_composition_tree &) = delete;

    device_result initialize(HWND window, const winrt::com_ptr<IDXGISwapChain3> &content,
                             const winrt::com_ptr<IDXGISwapChain3> &track, const winrt::com_ptr<IDXGISwapChain3> &thumb,
                             RECT client) noexcept
    {
        assert(window != nullptr && content.get() != nullptr && track.get() != nullptr && thumb.get() != nullptr);
        if (const auto result =
                check_result(::DCompositionCreateDevice3(nullptr, __uuidof(IDCompositionDevice), device_.put_void()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(device_->CreateTargetForHwnd(window, TRUE, target_.put()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(device_->CreateVisual(root_.put())); result != device_result::success)
        {
            return result;
        }
        for (std::size_t index = 0; index < content_visual_.size(); ++index)
        {
            if (const auto result = check_result(device_->CreateVisual(content_visual_[index].put()));
                result != device_result::success)
            {
                return result;
            }
        }
        if (const auto result = check_result(device_->CreateVisual(track_visual_.put()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(device_->CreateVisual(thumb_visual_.put()));
            result != device_result::success)
        {
            return result;
        }
        content_swapchain_ = content;
        track_swapchain_ = track;
        thumb_swapchain_ = thumb;

        // Keep both content visuals empty until their first swapchain image has
        // been presented. This also avoids exposing uninitialized buffers when
        // the initial content render is still in flight.
        if (const auto result = check_result(root_->AddVisual(content_visual_[0].get(), TRUE, nullptr));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result =
                check_result(root_->AddVisual(content_visual_[1].get(), TRUE, content_visual_[0].get()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(root_->AddVisual(track_visual_.get(), TRUE, content_visual_[1].get()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(root_->AddVisual(thumb_visual_.get(), TRUE, track_visual_.get()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(target_->SetRoot(root_.get())); result != device_result::success)
        {
            return result;
        }
        set_clip(client);
        // track/thumb content is initially empty as well; the worker installs
        // them after the first overlay render.
        content_visual_[0]->SetContent(nullptr);
        content_visual_[1]->SetContent(nullptr);
        set_scrollbar_visible(false);
        commit();
        return device_result::success;
    }

    void adopt_swapchains(const winrt::com_ptr<IDXGISwapChain3> &content, const winrt::com_ptr<IDXGISwapChain3> &track,
                          const winrt::com_ptr<IDXGISwapChain3> &thumb, RECT client, unsigned bar_width) noexcept
    {
        assert(content.get() != nullptr && track.get() != nullptr && thumb.get() != nullptr);
        content_swapchain_ = content;
        track_swapchain_ = track;
        thumb_swapchain_ = thumb;
        if (content_showing_)
        {
            content_visual_[0]->SetContent(content_swapchain_.get());
            if (second_segment_visible_)
            {
                content_visual_[1]->SetContent(content_swapchain_.get());
            }
        }
        if (scrollbar_visible_)
        {
            track_visual_->SetContent(track_swapchain_.get());
            thumb_visual_->SetContent(thumb_swapchain_.get());
        }
        set_clip(client);
        set_scrollbar_x(static_cast<float>(client.right - client.left) - static_cast<float>(bar_width));
    }

    void set_content_view(const content_view_state &state) noexcept
    {
        if (!state.shows_content())
        {
            if (content_showing_)
            {
                for (auto &visual : content_visual_)
                {
                    visual->SetContent(nullptr);
                }
                content_showing_ = false;
                second_segment_visible_ = false;
            }
            return;
        }
        if (!content_showing_)
        {
            content_visual_[0]->SetContent(content_swapchain_.get());
            content_showing_ = true;
        }
        const auto client_width = static_cast<interop::render>(state.client_extent.width);
        const auto split = static_cast<interop::render>(state.start_slot) * state.row_height;
        const auto full = D2D_RECT_F{0.0f, 0.0f, client_width, state.surface_height};
        if (state.start_slot == 0)
        {
            update_clip(content_visual_[0], first_clip_, first_clip_valid_, full);
            update_offset(content_visual_[0], first_offset_, first_offset_valid_,
                          static_cast<interop::render>(-state.offset_px));
            if (second_segment_visible_)
            {
                content_visual_[1]->SetContent(nullptr);
                second_segment_visible_ = false;
            }
            return;
        }
        if (!second_segment_visible_)
        {
            content_visual_[1]->SetContent(content_swapchain_.get());
            second_segment_visible_ = true;
        }
        const auto first_clip = D2D_RECT_F{0.0f, split, client_width, state.surface_height};
        const auto second_clip = D2D_RECT_F{0.0f, 0.0f, client_width, split};
        // DirectComposition resamples swapchain content for a fractional visual
        // offset, which blurs the glyph atlas pixels. Round the two segment
        // translations independently so the content stays pixel-aligned; the
        // clip rectangles remain at the exact ring row boundary.
        const auto first_offset = std::round(static_cast<interop::render>(-state.offset_px) - split);
        const auto second_offset = std::round(static_cast<interop::render>(-state.offset_px) +
                                              (static_cast<interop::render>(state.rows) * state.row_height - split));
        update_clip(content_visual_[0], first_clip_, first_clip_valid_, first_clip);
        update_offset(content_visual_[0], first_offset_, first_offset_valid_, first_offset);
        update_clip(content_visual_[1], second_clip_, second_clip_valid_, second_clip);
        update_offset(content_visual_[1], second_offset_, second_offset_valid_, second_offset);
    }

    void set_thumb_offset(float x, float y) noexcept
    {
        thumb_x_ = x;
        thumb_y_ = y;
        thumb_visual_->SetOffsetX(x);
        thumb_visual_->SetOffsetY(y);
    }

    void set_thumb_y(float y) noexcept
    {
        if (!scrollbar_visible_ || y == thumb_y_)
        {
            return;
        }
        thumb_y_ = y;
        thumb_visual_->SetOffsetY(y);
    }

    void set_scrollbar_x(float x) noexcept
    {
        track_visual_->SetOffsetX(x);
        track_visual_->SetOffsetY(0.0f);
        thumb_x_ = x;
        thumb_visual_->SetOffsetX(x);
    }

    void set_client_extent(RECT client, unsigned bar_width) noexcept
    {
        set_clip(client);
        set_scrollbar_x(static_cast<float>(client.right - client.left) - static_cast<float>(bar_width));
    }

    void set_scrollbar_visible(bool visible) noexcept
    {
        if (visible == scrollbar_visible_)
        {
            return;
        }
        scrollbar_visible_ = visible;
        if (visible)
        {
            track_visual_->SetContent(track_swapchain_.get());
            thumb_visual_->SetContent(thumb_swapchain_.get());
        }
        else
        {
            track_visual_->SetContent(nullptr);
            thumb_visual_->SetContent(nullptr);
        }
    }

    void set_clip(RECT client) noexcept
    {
        const D2D_RECT_F clip{static_cast<float>(client.left), static_cast<float>(client.top),
                              static_cast<float>(client.right), static_cast<float>(client.bottom)};
        if (const auto result = root_->SetClip(clip); result != S_OK)
        {
            LOG2("composition SetClip failed result=0x%08x", static_cast<unsigned>(result));
        }
    }

    void commit() noexcept
    {
        (void)check_result(device_->Commit());
    }

    [[nodiscard]] bool scrollbar_visible() const noexcept
    {
        return scrollbar_visible_;
    }

    [[nodiscard]] interop::render thumb_y() const noexcept
    {
        return thumb_y_;
    }

    void reset() noexcept
    {
        content_swapchain_ = {};
        track_swapchain_ = {};
        thumb_swapchain_ = {};
        thumb_visual_ = {};
        track_visual_ = {};
        content_visual_ = {};
        root_ = {};
        target_ = {};
        device_ = {};
        scrollbar_visible_ = false;
        content_showing_ = false;
        second_segment_visible_ = false;
        first_clip_valid_ = false;
        second_clip_valid_ = false;
        first_offset_valid_ = false;
        second_offset_valid_ = false;
    }

  private:
    static bool same_rect(const D2D_RECT_F &left, const D2D_RECT_F &right) noexcept
    {
        return left.left == right.left && left.top == right.top && left.right == right.right &&
               left.bottom == right.bottom;
    }

    static void update_clip(const winrt::com_ptr<IDCompositionVisual> &visual, D2D_RECT_F &cached, bool &valid,
                            const D2D_RECT_F &clip) noexcept
    {
        if (valid && same_rect(cached, clip))
        {
            return;
        }
        visual->SetClip(clip);
        cached = clip;
        valid = true;
    }

    static void update_offset(const winrt::com_ptr<IDCompositionVisual> &visual, float &cached, bool &valid,
                              float offset) noexcept
    {
        if (valid && cached == offset)
        {
            return;
        }
        visual->SetOffsetY(offset);
        cached = offset;
        valid = true;
    }

    winrt::com_ptr<IDCompositionDevice> device_;
    winrt::com_ptr<IDCompositionTarget> target_;
    winrt::com_ptr<IDCompositionVisual> root_;
    std::array<winrt::com_ptr<IDCompositionVisual>, 2> content_visual_{};
    winrt::com_ptr<IDCompositionVisual> track_visual_;
    winrt::com_ptr<IDCompositionVisual> thumb_visual_;
    winrt::com_ptr<IDXGISwapChain3> content_swapchain_;
    winrt::com_ptr<IDXGISwapChain3> track_swapchain_;
    winrt::com_ptr<IDXGISwapChain3> thumb_swapchain_;
    float thumb_x_{};
    float thumb_y_{};
    bool scrollbar_visible_{};
    bool content_showing_{};
    bool second_segment_visible_{};
    D2D_RECT_F first_clip_{};
    D2D_RECT_F second_clip_{};
    float first_offset_{};
    float second_offset_{};
    bool first_clip_valid_{};
    bool second_clip_valid_{};
    bool first_offset_valid_{};
    bool second_offset_valid_{};
};
} // namespace corehost::d3d12ui

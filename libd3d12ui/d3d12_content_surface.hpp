#pragma once

#include "d3d12_command_queue.hpp"
#include "d3d12_descriptor_heap.hpp"
#include "d3d12_result.hpp"
#include "d3d12_swapchain.hpp"
#include "libinterop/window_geometry.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <winrt/base.h>

#include <array>
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <vector>

namespace corehost::d3d12ui
{
// One composition swapchain backed by one persistent content texture. The
// texture is the ring-mapped content window; a swapchain buffer is only a
// presentable copy. Both content visuals sample the same swapchain, clipped to
// the two contiguous ring segments.
class d3d12_content_surface final
{
  public:
    d3d12_content_surface() = default;
    d3d12_content_surface(const d3d12_content_surface &) = delete;
    d3d12_content_surface &operator=(const d3d12_content_surface &) = delete;

    device_result initialize(ID3D12Device *device, d3d12_command_queue &queue, interop::window_extent extent)
    {
        assert(device != nullptr);
        assert(extent.width > 0 && extent.height > 0);
        device_.copy_from(device);
        extent_ = extent;
        if (const auto result = rtv_heap_.initialize(device, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, false);
            result != device_result::success)
        {
            return result;
        }
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = extent.width;
        desc.Height = extent.height;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        if (const auto result = check_result(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                                             D3D12_RESOURCE_STATE_COPY_SOURCE, nullptr,
                                                                             IID_PPV_ARGS(texture_.put())));
            result != device_result::success)
        {
            return result;
        }
        device->CreateRenderTargetView(texture_.get(), nullptr, rtv_heap_.cpu_handle(0));
        if (const auto result = swapchain_.initialize(device, queue, extent); result != device_result::success)
        {
            return result;
        }
        // FLIP_SEQUENTIAL guarantees that each back buffer keeps its contents
        // across Present. Both buffers therefore need one full initial copy;
        // later content updates copy only the regions that changed since that
        // buffer was last presented.
        const auto full = full_rect();
        for (auto &buffer_pending : pending_)
        {
            buffer_pending.clear();
            buffer_pending.push_back(full);
        }
        return device_result::success;
    }

    void begin_content(ID3D12GraphicsCommandList *command_list) noexcept
    {
        assert(command_list != nullptr && texture_ != nullptr);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = texture_.get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        command_list->ResourceBarrier(1, &barrier);
    }

    device_result end_content(ID3D12GraphicsCommandList *command_list, UINT &buffer_index, D3D12_RECT dirty_rect)
    {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = texture_.get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        command_list->ResourceBarrier(1, &barrier);

        add_pending(dirty_rect);

        ID3D12Resource *buffer{};
        if (const auto result = swapchain_.begin_copy_frame(command_list, buffer, buffer_index);
            result != device_result::success)
        {
            return result;
        }
        auto &pending = pending_[buffer_index];
        if (pending.empty())
        {
            command_list->CopyResource(buffer, texture_.get());
        }
        else if (is_full_rect(pending.front()))
        {
            command_list->CopyResource(buffer, texture_.get());
        }
        else
        {
            D3D12_TEXTURE_COPY_LOCATION source{};
            source.pResource = texture_.get();
            source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            source.SubresourceIndex = 0;
            D3D12_TEXTURE_COPY_LOCATION destination{};
            destination.pResource = buffer;
            destination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            destination.SubresourceIndex = 0;
            for (const auto &rect : pending)
            {
                const D3D12_BOX box{
                    0, static_cast<UINT>(rect.top), 0, static_cast<UINT>(rect.right), static_cast<UINT>(rect.bottom),
                    1};
                command_list->CopyTextureRegion(&destination, 0, static_cast<UINT>(rect.top), 0, &source, &box);
            }
        }
        pending.clear();
        swapchain_.end_copy_frame(command_list, buffer_index);
        return device_result::success;
    }

    device_result present(UINT buffer_index) noexcept
    {
        return swapchain_.present(buffer_index, nullptr);
    }

    [[nodiscard]] ID3D12Resource *texture() noexcept
    {
        return texture_.get();
    }

    [[nodiscard]] D3D12_CPU_DESCRIPTOR_HANDLE rtv() const noexcept
    {
        return rtv_heap_.cpu_handle(0);
    }

    [[nodiscard]] interop::window_extent extent() const noexcept
    {
        return extent_;
    }

    [[nodiscard]] d3d12_swapchain &swapchain() noexcept
    {
        return swapchain_;
    }

    [[nodiscard]] IDXGISwapChain3 *swapchain_ptr() noexcept
    {
        return swapchain_.get();
    }

    void reset() noexcept
    {
        swapchain_.reset();
        rtv_heap_.reset();
        texture_ = {};
        device_ = {};
        extent_ = {};
        for (auto &buffer_pending : pending_)
        {
            buffer_pending.clear();
        }
    }

  private:
    [[nodiscard]] D3D12_RECT full_rect() const noexcept
    {
        return D3D12_RECT{0, 0, static_cast<LONG>(extent_.width), static_cast<LONG>(extent_.height)};
    }

    [[nodiscard]] bool is_full_rect(const D3D12_RECT &rect) const noexcept
    {
        const auto full = full_rect();
        return rect.left <= full.left && rect.top <= full.top && rect.right >= full.right && rect.bottom >= full.bottom;
    }

    void add_pending(D3D12_RECT rect)
    {
        const auto full = full_rect();
        rect.left = std::max(rect.left, full.left);
        rect.top = std::max(rect.top, full.top);
        rect.right = std::min(rect.right, full.right);
        rect.bottom = std::min(rect.bottom, full.bottom);
        if (rect.left >= rect.right || rect.top >= rect.bottom)
        {
            return;
        }
        for (auto &buffer_pending : pending_)
        {
            if (!buffer_pending.empty() && is_full_rect(buffer_pending.front()))
            {
                continue;
            }
            if (is_full_rect(rect))
            {
                buffer_pending.clear();
                buffer_pending.push_back(full);
                continue;
            }
            bool merged = true;
            while (merged)
            {
                merged = false;
                for (auto i = buffer_pending.begin(); i != buffer_pending.end(); ++i)
                {
                    if (rect.top <= i->bottom && rect.bottom >= i->top)
                    {
                        rect.top = std::min(rect.top, i->top);
                        rect.bottom = std::max(rect.bottom, i->bottom);
                        buffer_pending.erase(i);
                        merged = true;
                        break;
                    }
                }
            }
            buffer_pending.push_back(rect);
        }
    }

    winrt::com_ptr<ID3D12Device> device_;
    interop::window_extent extent_{};
    winrt::com_ptr<ID3D12Resource> texture_;
    d3d12_descriptor_heap rtv_heap_;
    d3d12_swapchain swapchain_;
    std::array<std::vector<D3D12_RECT>, 2> pending_{};
};
} // namespace corehost::d3d12ui

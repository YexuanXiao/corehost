#pragma once

#include "d3d12_command_queue.hpp"
#include "d3d12_descriptor_heap.hpp"
#include "d3d12_result.hpp"
#include "libinterop/window_geometry.hpp"
#include "utility/log.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <winrt/base.h>

#include <array>
#include <cassert>
#include <chrono>

namespace corehost::d3d12ui
{
// Owns the composition swap chain, its back buffers and its RTV heap.
class d3d12_swapchain final
{
  public:
    d3d12_swapchain() = default;
    d3d12_swapchain(const d3d12_swapchain &) = delete;
    d3d12_swapchain &operator=(const d3d12_swapchain &) = delete;

    device_result initialize(ID3D12Device *device, d3d12_command_queue &queue, interop::window_extent size)
    {
        assert(device != nullptr);
        assert(size.width > 0 && size.height > 0);
        device_.copy_from(device);

        if (const auto result = rtv_heap_.initialize(device, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 2, false);
            result != device_result::success)
        {
            return result;
        }

        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = static_cast<UINT>(size.width);
        desc.Height = static_cast<UINT>(size.height);
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        if (const auto result = create_swapchain(queue, desc); result != device_result::success)
        {
            return result;
        }
        return create_rtvs();
    }

    device_result resize(interop::window_extent size)
    {
        if (!swapchain_ || size.width <= 0 || size.height <= 0)
        {
            return device_result::success;
        }
        valid_ = false;
        backbuffers_[0] = {};
        backbuffers_[1] = {};
        if (const auto result = check_result(swapchain_->ResizeBuffers(
                0, static_cast<UINT>(size.width), static_cast<UINT>(size.height), DXGI_FORMAT_UNKNOWN, 0));
            result != device_result::success)
        {
            return result;
        }
        return create_rtvs();
    }

    device_result begin_frame(ID3D12GraphicsCommandList *command_list, D3D12_CPU_DESCRIPTOR_HANDLE &rtv, UINT &index)
    {
        assert(valid_);
        if (!valid_)
        {
            return device_result::failed;
        }
        index = swapchain_->GetCurrentBackBufferIndex();
        assert(index < 2);
        auto &buffer = backbuffers_[index];
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = buffer.get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore =
            initialized_[index] ? D3D12_RESOURCE_STATE_PRESENT : D3D12_RESOURCE_STATE_COMMON;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        command_list->ResourceBarrier(1, &barrier);
        rtv = rtv_heap_.cpu_handle(index);
        return device_result::success;
    }

    void end_frame(ID3D12GraphicsCommandList *command_list, UINT index)
    {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = backbuffers_[index].get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        command_list->ResourceBarrier(1, &barrier);
    }

    // Composition-swapchain copy path. The persistent content texture is the
    // complete frame; the swapchain buffer is only a presentable copy target.
    device_result begin_copy_frame(ID3D12GraphicsCommandList *command_list, ID3D12Resource *&buffer, UINT &index)
    {
        assert(valid_);
        if (!valid_)
        {
            return device_result::failed;
        }
        index = swapchain_->GetCurrentBackBufferIndex();
        assert(index < 2);
        auto &target = backbuffers_[index];
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = target.get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore =
            initialized_[index] ? D3D12_RESOURCE_STATE_PRESENT : D3D12_RESOURCE_STATE_COMMON;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
        command_list->ResourceBarrier(1, &barrier);
        buffer = target.get();
        return device_result::success;
    }

    void end_copy_frame(ID3D12GraphicsCommandList *command_list, UINT index)
    {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = backbuffers_[index].get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        command_list->ResourceBarrier(1, &barrier);
    }

    device_result present(UINT index, const RECT *dirty)
    {
        DXGI_PRESENT_PARAMETERS parameters{};
        RECT dirty_rect{};
        if (dirty != nullptr && dirty->left < dirty->right && dirty->top < dirty->bottom)
        {
            dirty_rect = *dirty;
            parameters.DirtyRectsCount = 1;
            parameters.pDirtyRects = &dirty_rect;
        }
        auto swapchain = swapchain_.get();

        // Submit only once. If the device is already lost, retrying an empty
        // presentation cannot succeed; let the renderer's recovery path handle it.
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto present_start = std::chrono::steady_clock::now();
#endif
        const auto classified = check_result(swapchain->Present1(0, 0, &parameters));
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto present_ms =
            std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - present_start).count();
        LOG2("Present1 result=%u index=%u dirty=%u rect=(%ld,%ld,%ld,%ld) ms=%.3f", static_cast<unsigned>(classified),
             index, parameters.DirtyRectsCount, dirty_rect.left, dirty_rect.top, dirty_rect.right, dirty_rect.bottom,
             present_ms);
#endif
        if (classified != device_result::success)
        {
            return classified;
        }
        initialized_[index] = true;
        return device_result::success;
    }

    [[nodiscard]] IDXGISwapChain3 *get() noexcept
    {
        return swapchain_.get();
    }

    void reset() noexcept
    {
        backbuffers_[0] = {};
        backbuffers_[1] = {};
        rtv_heap_.reset();
        swapchain_ = {};
        initialized_[0] = false;
        initialized_[1] = false;
        valid_ = false;
        device_ = {};
    }

  private:
    device_result create_swapchain(d3d12_command_queue &queue, const DXGI_SWAP_CHAIN_DESC1 &desc)
    {
        winrt::com_ptr<IDXGIFactory2> factory;
        if (const auto result = check_result(CreateDXGIFactory2(0, IID_PPV_ARGS(factory.put())));
            result != device_result::success)
        {
            return result;
        }
        winrt::com_ptr<IDXGISwapChain1> created;
        if (const auto result =
                check_result(factory->CreateSwapChainForComposition(queue.get(), &desc, nullptr, created.put()));
            result != device_result::success)
        {
            return result;
        }
        swapchain_ = created.as<IDXGISwapChain3>();
        return device_result::success;
    }

    device_result create_rtvs()
    {
        valid_ = false;
        for (UINT index = 0; index < 2; ++index)
        {
            backbuffers_[index] = {};
            if (const auto result = check_result(swapchain_->GetBuffer(index, IID_PPV_ARGS(backbuffers_[index].put())));
                result != device_result::success)
            {
                return result;
            }
            device_->CreateRenderTargetView(backbuffers_[index].get(), nullptr, rtv_heap_.cpu_handle(index));
            initialized_[index] = false;
        }
        valid_ = true;
        return device_result::success;
    }

    winrt::com_ptr<ID3D12Device> device_;
    winrt::com_ptr<IDXGISwapChain3> swapchain_;
    d3d12_descriptor_heap rtv_heap_;
    winrt::com_ptr<ID3D12Resource> backbuffers_[2];
    bool initialized_[2]{};
    bool valid_{};
};
} // namespace corehost::d3d12ui

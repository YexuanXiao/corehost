#pragma once

#include "d3d12_result.hpp"
#include "d3d12_command_context.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <dcomp.h>
#include <dxgi1_6.h>
#include <winrt/base.h>

#include "utility/log.hpp"

#include <array>

namespace corehost::d3d12ui
{
// Owns the composition swap chains, their RTV heaps and the two DComp
// visuals. Drawing remains in the renderer; this class only manages frame
// acquisition, barriers and presentation.
class d3d12_composition_layers
{
  public:
    d3d12_composition_layers() = default;
    d3d12_composition_layers(const d3d12_composition_layers &) = delete;
    d3d12_composition_layers &operator=(const d3d12_composition_layers &) = delete;

    device_result initialize(HWND window, ID3D12Device *device, d3d12_command_context &commands)
    {
        window_ = window;
        device_.copy_from(device);

        winrt::com_ptr<IDXGIFactory2> factory;
        if (const auto result = check_result(CreateDXGIFactory2(0, IID_PPV_ARGS(factory.put())));
            result != device_result::success)
        {
            return result;
        }

        RECT client{};
        if (::GetClientRect(window_, &client) == FALSE)
        {
            winrt::throw_last_error();
        }
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = static_cast<UINT>(client.right - client.left);
        desc.Height = static_cast<UINT>(client.bottom - client.top);
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;

        if (const auto result = create_swapchain(commands, desc); result != device_result::success)
        {
            return result;
        }

        D3D12_DESCRIPTOR_HEAP_DESC heap_desc{};
        heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heap_desc.NumDescriptors = 2;
        if (const auto result = check_result(device_->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(rtv_heap_.put())));
            result != device_result::success)
        {
            return result;
        }
        rtv_size_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

        if (const auto result = check_result(
                ::DCompositionCreateDevice3(nullptr, __uuidof(IDCompositionDevice), dcomp_device_.put_void()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(dcomp_device_->CreateTargetForHwnd(window_, TRUE, target_.put()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(dcomp_device_->CreateVisual(root_visual_.put()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(dcomp_device_->CreateVisual(content_visual_.put()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(content_visual_->SetContent(swapchain_.get()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(root_visual_->AddVisual(content_visual_.get(), TRUE, nullptr));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(target_->SetRoot(root_visual_.get())); result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(dcomp_device_->Commit()); result != device_result::success)
        {
            return result;
        }
        return create_rtvs();
    }

    device_result resize(UINT width, UINT height)
    {
        if (!swapchain_ || width == 0 || height == 0)
        {
            return device_result::success;
        }
        backbuffers_[0] = {};
        backbuffers_[1] = {};
        if (const auto result = check_result(swapchain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0));
            result != device_result::success)
        {
            return result;
        }
        return create_rtvs();
    }

    device_result begin_frame(ID3D12GraphicsCommandList *command_list, D3D12_CPU_DESCRIPTOR_HANDLE &rtv, UINT &index)
    {
        index = swapchain_->GetCurrentBackBufferIndex();
        auto &buffer = backbuffers_[index];
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = buffer.get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore =
            initialized_[index] ? D3D12_RESOURCE_STATE_PRESENT : D3D12_RESOURCE_STATE_COMMON;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        command_list->ResourceBarrier(1, &barrier);
        rtv = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
        rtv.ptr += static_cast<SIZE_T>(index) * rtv_size_;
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

        // 只提交一次。失败时 check_result 归类：不可恢复的抛出，device_lost 返回给
        // 调用方，由渲染线程既有的设备恢复路径重新创建 swap chain 后再来一轮。
        // 不在这里拿空参数再提交一次——设备已经失去，重试必然同样失败；这只是把
        // 同一个失败在本地多跑一遍，白白推迟交给恢复路径的时机。
        if (const auto classified = check_result(swapchain->Present1(1, 0, &parameters));
            classified != device_result::success)
        {
            return classified;
        }
        initialized_[index] = true;
        return device_result::success;
    }

    void reset() noexcept
    {
        backbuffers_[0] = {};
        backbuffers_[1] = {};
        rtv_heap_ = {};
        swapchain_ = {};
        content_visual_ = {};
        root_visual_ = {};
        target_ = {};
        dcomp_device_ = {};
        device_ = {};
        rtv_size_ = 0;
        initialized_[0] = false;
        initialized_[1] = false;
    }

  private:
    device_result create_swapchain(d3d12_command_context &commands, const DXGI_SWAP_CHAIN_DESC1 &desc)
    {
        if (const auto result = commands.create_composition_swapchain(desc, swapchain_);
            result != device_result::success)
        {
            return result;
        }
        return device_result::success;
    }

    device_result create_rtvs()
    {
        auto handle = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
        for (UINT index = 0; index < 2; ++index)
        {
            backbuffers_[index] = {};
            if (const auto result = check_result(swapchain_->GetBuffer(index, IID_PPV_ARGS(backbuffers_[index].put())));
                result != device_result::success)
            {
                return result;
            }
            device_->CreateRenderTargetView(backbuffers_[index].get(), nullptr, handle);
            handle.ptr += rtv_size_;
            initialized_[index] = false;
        }
        return device_result::success;
    }

    HWND window_{};
    winrt::com_ptr<ID3D12Device> device_;
    winrt::com_ptr<IDXGISwapChain3> swapchain_;
    winrt::com_ptr<IDCompositionDevice> dcomp_device_;
    winrt::com_ptr<IDCompositionTarget> target_;
    winrt::com_ptr<IDCompositionVisual> root_visual_;
    winrt::com_ptr<IDCompositionVisual> content_visual_;
    winrt::com_ptr<ID3D12DescriptorHeap> rtv_heap_;
    winrt::com_ptr<ID3D12Resource> backbuffers_[2];
    UINT rtv_size_{};
    bool initialized_[2]{};
};
} // namespace corehost::d3d12ui

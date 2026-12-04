#pragma once

#include "d3d12_result.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <winrt/base.h>

#include "win32/event.hpp"

#include <cstdint>
#include <functional>

namespace corehost::d3d12ui
{
// Owns the direct command queue, the single allocator/command list pair and
// the fence used to serialize reuse. Recording is exposed as a callback so
// callers never receive the owned COM objects.
class d3d12_command_context
{
  public:
    d3d12_command_context() = default;
    d3d12_command_context(const d3d12_command_context &) = delete;
    d3d12_command_context &operator=(const d3d12_command_context &) = delete;

    device_result initialize(ID3D12Device *device)
    {
        D3D12_COMMAND_QUEUE_DESC queue_desc{};
        queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (const auto result = check_result(device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(queue_.put())));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(
                device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(allocator_.put())));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(device->CreateCommandList(
                0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator_.get(), nullptr, IID_PPV_ARGS(command_list_.put())));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(command_list_->Close()); result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(fence_.put())));
            result != device_result::success)
        {
            return result;
        }
        fence_event_ = win32::event{win32::create_tag, false, false};
        return device_result::success;
    }

    device_result record(const std::function<device_result(ID3D12GraphicsCommandList *)> &encode)
    {
        if (!queue_ || !allocator_ || !command_list_)
        {
            return device_result::failed;
        }
        if (const auto result = wait(); result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(allocator_->Reset()); result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(command_list_->Reset(allocator_.get(), nullptr));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = encode(command_list_.get()); result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(command_list_->Close()); result != device_result::success)
        {
            return result;
        }
        ID3D12CommandList *lists[] = {command_list_.get()};
        queue_->ExecuteCommandLists(1, lists);
        return device_result::success;
    }

    device_result wait()
    {
        if (!queue_ || !fence_)
        {
            return device_result::success;
        }
        const auto value = ++fence_value_;
        if (const auto result = check_result(queue_->Signal(fence_.get(), value)); result != device_result::success)
        {
            return result;
        }
        if (fence_->GetCompletedValue() < value)
        {
            if (const auto result = check_result(fence_->SetEventOnCompletion(value, fence_event_.get()));
                result != device_result::success)
            {
                return result;
            }
            fence_event_.wait();
        }
        return device_result::success;
    }

    device_result create_composition_swapchain(const DXGI_SWAP_CHAIN_DESC1 &desc,
                                               winrt::com_ptr<IDXGISwapChain3> &swapchain)
    {
        winrt::com_ptr<IDXGIFactory2> factory;
        if (const auto result = check_result(CreateDXGIFactory2(0, IID_PPV_ARGS(factory.put())));
            result != device_result::success)
        {
            return result;
        }
        winrt::com_ptr<IDXGISwapChain1> created;
        if (const auto result =
                check_result(factory->CreateSwapChainForComposition(queue_.get(), &desc, nullptr, created.put()));
            result != device_result::success)
        {
            return result;
        }
        swapchain = created.as<IDXGISwapChain3>();
        return device_result::success;
    }

    void reset() noexcept
    {
        fence_event_.clear();
        fence_value_ = 0;
        fence_ = {};
        command_list_ = {};
        allocator_ = {};
        queue_ = {};
    }

  private:
    winrt::com_ptr<ID3D12CommandQueue> queue_;
    winrt::com_ptr<ID3D12CommandAllocator> allocator_;
    winrt::com_ptr<ID3D12GraphicsCommandList> command_list_;
    winrt::com_ptr<ID3D12Fence> fence_;
    win32::event fence_event_;
    std::uint64_t fence_value_{};
};
} // namespace corehost::d3d12ui

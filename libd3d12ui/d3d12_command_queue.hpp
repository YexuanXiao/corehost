#pragma once

#include "d3d12_result.hpp"
#include "win32/event.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include <cassert>
#include <cstdint>

namespace corehost::d3d12ui
{
// Owns the direct command queue and its fence. Frame recording and resource
// lifetime stay with the caller; this class only submits and synchronizes.
class d3d12_command_queue final
{
  public:
    d3d12_command_queue() = default;
    d3d12_command_queue(const d3d12_command_queue &) = delete;
    d3d12_command_queue &operator=(const d3d12_command_queue &) = delete;

    device_result initialize(ID3D12Device *device)
    {
        assert(device != nullptr);
        D3D12_COMMAND_QUEUE_DESC queue_desc{};
        queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (const auto result = check_result(device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(queue_.put())));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(fence_.put())));
            result != device_result::success)
        {
            return result;
        }
        fence_event_ = win32::event{win32::create_tag, false, false};
        fence_value_ = 0;
        return device_result::success;
    }

    [[nodiscard]] ID3D12CommandQueue *get() noexcept
    {
        return queue_.get();
    }

    [[nodiscard]] std::uint64_t next_fence_value() const noexcept
    {
        return fence_value_ + 1;
    }

    void execute(ID3D12GraphicsCommandList *command_list) noexcept
    {
        assert(queue_ != nullptr && command_list != nullptr);
        ID3D12CommandList *lists[]{command_list};
        queue_->ExecuteCommandLists(1, lists);
    }

    device_result signal(std::uint64_t value)
    {
        assert(queue_ != nullptr && fence_ != nullptr);
        assert(value > fence_value_);
        const auto result = check_result(queue_->Signal(fence_.get(), value));
        if (result == device_result::success)
        {
            fence_value_ = value;
        }
        return result;
    }

    device_result wait(std::uint64_t value)
    {
        if (!fence_ || value == 0 || fence_->GetCompletedValue() >= value)
        {
            return device_result::success;
        }
        if (const auto result = check_result(fence_->SetEventOnCompletion(value, fence_event_.get()));
            result != device_result::success)
        {
            return result;
        }
        fence_event_.wait();
        return device_result::success;
    }

    void reset() noexcept
    {
        fence_event_.clear();
        fence_value_ = 0;
        fence_ = {};
        queue_ = {};
    }

  private:
    winrt::com_ptr<ID3D12CommandQueue> queue_;
    winrt::com_ptr<ID3D12Fence> fence_;
    win32::event fence_event_;
    std::uint64_t fence_value_{};
};
} // namespace corehost::d3d12ui

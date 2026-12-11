#pragma once

#include "d3d12_result.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include "win32/event.hpp"
#include "utility/log.hpp"

#include <chrono>
#include <concepts>
#include <cstdint>
#include <functional>
#include <type_traits>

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

    // The callback is invoked synchronously before record returns, so type
    // erasure buys nothing here. Keeping it a template avoids a heap allocation
    // for larger captures and lets the compiler inline the encoder.
    template <typename Encode>
        requires std::invocable<Encode &, ID3D12GraphicsCommandList *> &&
                 std::same_as<std::invoke_result_t<Encode &, ID3D12GraphicsCommandList *>, device_result>
    device_result record(Encode &&encode)
    {
        if (!queue_ || !allocator_ || !command_list_)
        {
            return device_result::failed;
        }
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto record_start = std::chrono::steady_clock::now();
        const auto wait_start = record_start;
#endif
        if (const auto result = wait(); result != device_result::success)
        {
            return result;
        }
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto wait_end = std::chrono::steady_clock::now();
#endif
        if (const auto result = check_result(allocator_->Reset()); result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(command_list_->Reset(allocator_.get(), nullptr));
            result != device_result::success)
        {
            return result;
        }
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto encode_start = std::chrono::steady_clock::now();
#endif
        if (const auto result = std::invoke(encode, command_list_.get()); result != device_result::success)
        {
            (void)command_list_->Close();
            return result;
        }
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto encode_end = std::chrono::steady_clock::now();
#endif
        if (const auto result = check_result(command_list_->Close()); result != device_result::success)
        {
            return result;
        }
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto close_end = std::chrono::steady_clock::now();
#endif
        ID3D12CommandList *lists[] = {command_list_.get()};
        queue_->ExecuteCommandLists(1, lists);
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto execute_end = std::chrono::steady_clock::now();
        const auto duration = [](auto begin, auto end) {
            return std::chrono::duration<float, std::milli>(end - begin).count();
        };
        LOG2("record wait=%.3f encode=%.3f close=%.3f execute=%.3f total=%.3f", duration(wait_start, wait_end),
             duration(encode_start, encode_end), duration(encode_end, close_end), duration(close_end, execute_end),
             duration(record_start, execute_end));
#endif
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

    [[nodiscard]] ID3D12CommandQueue *queue() const noexcept
    {
        return queue_.get();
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

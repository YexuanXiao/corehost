#pragma once

#include "d3d12_command_queue.hpp"
#include "d3d12_frame_recorder.hpp"
#include "d3d12_result.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include <cassert>
#include <cstdint>

namespace corehost::d3d12ui
{
// One reusable frame in a single-frame-in-flight renderer. Begin waits for the
// previous submit, resets the allocator and command list, and exposes the
// recorder; submit closes, executes and signals the frame fence.
class d3d12_frame_context final
{
  public:
    d3d12_frame_context() = default;
    d3d12_frame_context(const d3d12_frame_context &) = delete;
    d3d12_frame_context &operator=(const d3d12_frame_context &) = delete;

    device_result initialize(ID3D12Device *device, d3d12_command_queue &queue)
    {
        assert(device != nullptr);
        queue_ = &queue;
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
        // D3D12 requires a new command list to be closed before Reset.
        if (const auto result = check_result(command_list_->Close()); result != device_result::success)
        {
            return result;
        }
        recorder_ = d3d12_frame_recorder{command_list_.get()};
        return device_result::success;
    }

    device_result begin()
    {
        assert(queue_ != nullptr && allocator_ != nullptr && command_list_ != nullptr);
        assert(!recording_);
        if (const auto result = wait_previous(); result != device_result::success)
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
        recording_ = true;
        return device_result::success;
    }

    device_result submit()
    {
        assert(queue_ != nullptr && command_list_ != nullptr);
        assert(recording_);
        if (const auto result = check_result(command_list_->Close()); result != device_result::success)
        {
            recording_ = false;
            return result;
        }
        recording_ = false;
        const auto value = queue_->next_fence_value();
        queue_->execute(command_list_.get());
        if (const auto result = queue_->signal(value); result != device_result::success)
        {
            return result;
        }
        fence_value_ = value;
        submitted_ = true;
        return device_result::success;
    }

    device_result wait_previous()
    {
        if (queue_ == nullptr || !submitted_)
        {
            return device_result::success;
        }
        const auto result = queue_->wait(fence_value_);
        if (result == device_result::success)
        {
            submitted_ = false;
        }
        return result;
    }

    // Drops an unfinished recording without submitting it. This is used only
    // after a recording error; the allocator cannot be reset while the command
    // list is still open, so close it first.
    void abort() noexcept
    {
        if (recording_ && command_list_)
        {
            (void)command_list_->Close();
        }
        recording_ = false;
    }

    [[nodiscard]] d3d12_frame_recorder &recorder() noexcept
    {
        assert(recording_);
        return recorder_;
    }

    void reset() noexcept
    {
        recorder_.reset();
        command_list_ = {};
        allocator_ = {};
        queue_ = nullptr;
        fence_value_ = 0;
        recording_ = false;
        submitted_ = false;
    }

  private:
    d3d12_command_queue *queue_{};
    winrt::com_ptr<ID3D12CommandAllocator> allocator_;
    winrt::com_ptr<ID3D12GraphicsCommandList> command_list_;
    d3d12_frame_recorder recorder_;
    std::uint64_t fence_value_{};
    bool recording_{};
    bool submitted_{};
};
} // namespace corehost::d3d12ui

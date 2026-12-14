#pragma once

#include <Windows.h>
#include <d3d12.h>

#include <cassert>

namespace corehost::d3d12ui
{
// Non-owning view of the command list being recorded for one frame. Higher
// layers record GPU work through this object instead of carrying their own
// command list pointer and repeating barrier setup.
class d3d12_frame_recorder final
{
  public:
    d3d12_frame_recorder() = default;
    explicit d3d12_frame_recorder(ID3D12GraphicsCommandList *command_list) noexcept : command_list_{command_list}
    {
    }

    [[nodiscard]] ID3D12GraphicsCommandList *command_list() noexcept
    {
        assert(command_list_ != nullptr);
        return command_list_;
    }

    void transition_resource(ID3D12Resource *resource, D3D12_RESOURCE_STATES before,
                             D3D12_RESOURCE_STATES after) const noexcept
    {
        assert(command_list_ != nullptr && resource != nullptr);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = resource;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = before;
        barrier.Transition.StateAfter = after;
        command_list_->ResourceBarrier(1, &barrier);
    }

    void copy_texture_region(const D3D12_TEXTURE_COPY_LOCATION &destination,
                             const D3D12_TEXTURE_COPY_LOCATION &source) const noexcept
    {
        assert(command_list_ != nullptr);
        command_list_->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
    }

    void reset() noexcept
    {
        command_list_ = nullptr;
    }

  private:
    ID3D12GraphicsCommandList *command_list_{};
};
} // namespace corehost::d3d12ui

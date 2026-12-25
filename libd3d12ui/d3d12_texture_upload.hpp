#pragma once

#include "d3d12_result.hpp"
#include "d3d12_upload_arena.hpp"
#include "libinterop/image_geometry.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>

namespace corehost::d3d12ui
{
namespace detail
{
inline void transition_resource(ID3D12GraphicsCommandList &command_list, ID3D12Resource &resource,
                                D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) noexcept
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = &resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    command_list.ResourceBarrier(1, &barrier);
}
} // namespace detail

// Records a texture upload into the current frame. No command list is created
// and no GPU wait is performed here; the frame context owns both.
inline device_result upload_texture(ID3D12Device &device, ID3D12GraphicsCommandList &command_list,
                                    d3d12_upload_arena &arena, DXGI_FORMAT format, UINT pixel_bytes,
                                    std::span<const std::uint8_t> pixels, interop::texture_extent size,
                                    winrt::com_ptr<ID3D12Resource> &destination, bool &reused)
{
    assert(size.width != 0 && size.height != 0);
    assert(pixel_bytes != 0);
    assert(pixels.size() >= static_cast<std::size_t>(size.width) * size.height * pixel_bytes);
    const auto width = size.width;
    const auto height = size.height;

    reused = false;
    if (destination)
    {
        const auto existing = destination->GetDesc();
        reused = existing.Width == width && existing.Height == height && existing.Format == format;
    }

    winrt::com_ptr<ID3D12Resource> replacement;
    if (!reused)
    {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = width;
        desc.Height = height;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        if (const auto result = check_result(device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                                            D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                                            IID_PPV_ARGS(replacement.put())));
            result != device_result::success)
        {
            return result;
        }
    }

    ID3D12Resource &target = reused ? *destination.get() : *replacement.get();
    const auto row_bytes = width * pixel_bytes;
    const auto row_pitch =
        (row_bytes + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) & ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1);
    const auto upload_size = static_cast<std::size_t>(row_pitch) * height;
    d3d12_upload_arena::allocation allocation;
    if (const auto result = arena.allocate(device, upload_size, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT, allocation);
        result != device_result::success)
    {
        return result;
    }
    auto *destination_bytes = allocation.mapped;
    if (row_pitch == row_bytes)
    {
        std::memcpy(destination_bytes, pixels.data(), static_cast<std::size_t>(row_bytes) * height);
    }
    else
    {
        for (UINT row = 0; row < height; ++row)
        {
            std::memcpy(destination_bytes + static_cast<std::size_t>(row) * row_pitch,
                        pixels.data() + static_cast<std::size_t>(row) * row_bytes, row_bytes);
        }
    }

    D3D12_TEXTURE_COPY_LOCATION destination_location{};
    destination_location.pResource = &target;
    destination_location.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    destination_location.SubresourceIndex = 0;
    D3D12_TEXTURE_COPY_LOCATION source_location{};
    source_location.pResource = allocation.resource.get();
    source_location.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    source_location.PlacedFootprint.Offset = allocation.offset;
    source_location.PlacedFootprint.Footprint.Format = format;
    source_location.PlacedFootprint.Footprint.Width = width;
    source_location.PlacedFootprint.Footprint.Height = height;
    source_location.PlacedFootprint.Footprint.Depth = 1;
    source_location.PlacedFootprint.Footprint.RowPitch = row_pitch;

    if (reused)
    {
        detail::transition_resource(command_list, target, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                    D3D12_RESOURCE_STATE_COPY_DEST);
    }
    command_list.CopyTextureRegion(&destination_location, 0, 0, 0, &source_location, nullptr);
    detail::transition_resource(command_list, target, D3D12_RESOURCE_STATE_COPY_DEST,
                                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    if (!reused)
    {
        destination = std::move(replacement);
    }
    return device_result::success;
}
} // namespace corehost::d3d12ui

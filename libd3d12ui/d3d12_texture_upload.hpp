#pragma once

#include "d3d12_command_context.hpp"
#include "libinterop/image_geometry.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <span>

namespace corehost::d3d12ui
{
// Owns the persistently-mapped upload buffer shared by texture uploads. The
// caller owns the destination texture and the SRV; this class only performs
// the staging copy and state transitions.
class d3d12_texture_uploader
{
  public:
    d3d12_texture_uploader() = default;
    d3d12_texture_uploader(const d3d12_texture_uploader &) = delete;
    d3d12_texture_uploader &operator=(const d3d12_texture_uploader &) = delete;

    device_result upload(ID3D12Device *device, d3d12_command_context &commands, DXGI_FORMAT format, UINT pixel_bytes,
                         std::span<const std::uint8_t> pixels, interop::texture_extent size,
                         winrt::com_ptr<ID3D12Resource> &destination, bool &reused)
    {
        assert(device != nullptr);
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

        // Keep the old destination alive until the replacement copy has been
        // recorded. Commands from the previous frame may still sample it.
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
            if (const auto result = check_result(
                    device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
                                                    nullptr, IID_PPV_ARGS(replacement.put())));
                result != device_result::success)
            {
                return result;
            }
        }

        auto *target = reused ? destination.get() : replacement.get();
        const auto row_bytes = width * pixel_bytes;
        const auto row_pitch =
            (row_bytes + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) & ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1);
        const auto upload_size = static_cast<UINT64>(row_pitch) * height;
        // The staging buffer is shared by every texture upload in a frame. A
        // previous CopyTextureRegion may still be reading it asynchronously,
        // so wait before overwriting. Without this, uploading the text atlas
        // and then the color atlas in the same frame corrupts the first copy.
        if (const auto result = commands.wait(); result != device_result::success)
        {
            return result;
        }
        if (const auto result = ensure_staging(device, upload_size); result != device_result::success)
        {
            return result;
        }

        auto *destination_bytes = static_cast<std::uint8_t *>(staging_mapped_);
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
        destination_location.pResource = target;
        destination_location.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        destination_location.SubresourceIndex = 0;
        D3D12_TEXTURE_COPY_LOCATION source_location{};
        source_location.pResource = staging_.get();
        source_location.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        source_location.PlacedFootprint.Footprint.Format = format;
        source_location.PlacedFootprint.Footprint.Width = width;
        source_location.PlacedFootprint.Footprint.Height = height;
        source_location.PlacedFootprint.Footprint.Depth = 1;
        source_location.PlacedFootprint.Footprint.RowPitch = row_pitch;

        const auto record_result = commands.record([&](ID3D12GraphicsCommandList *command_list) {
            if (reused)
            {
                D3D12_RESOURCE_BARRIER to_copy{};
                to_copy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                to_copy.Transition.pResource = target;
                to_copy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                to_copy.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                to_copy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                command_list->ResourceBarrier(1, &to_copy);
            }
            command_list->CopyTextureRegion(&destination_location, 0, 0, 0, &source_location, nullptr);
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = target;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            command_list->ResourceBarrier(1, &barrier);
            return device_result::success;
        });
        if (record_result != device_result::success)
        {
            return record_result;
        }

        if (!reused)
        {
            destination = std::move(replacement);
        }
        return device_result::success;
    }

    void reset() noexcept
    {
        if (staging_ && staging_mapped_ != nullptr)
        {
            staging_->Unmap(0, nullptr);
        }
        staging_ = {};
        staging_size_ = 0;
        staging_mapped_ = nullptr;
    }

  private:
    device_result ensure_staging(ID3D12Device *device, UINT64 size)
    {
        if (staging_ && staging_size_ >= size)
        {
            return device_result::success;
        }

        const auto grow = std::max<UINT64>(size, staging_size_ * 2);
        if (staging_ && staging_mapped_ != nullptr)
        {
            staging_->Unmap(0, nullptr);
        }
        staging_ = {};
        staging_size_ = 0;
        staging_mapped_ = nullptr;

        D3D12_HEAP_PROPERTIES upload_heap{};
        upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC upload_desc{};
        upload_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        upload_desc.Width = grow;
        upload_desc.Height = 1;
        upload_desc.DepthOrArraySize = 1;
        upload_desc.MipLevels = 1;
        upload_desc.SampleDesc.Count = 1;
        upload_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (const auto result = check_result(device->CreateCommittedResource(
                &upload_heap, D3D12_HEAP_FLAG_NONE, &upload_desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                IID_PPV_ARGS(staging_.put())));
            result != device_result::success)
        {
            return result;
        }

        void *mapped{};
        const auto map_result = staging_->Map(0, nullptr, &mapped);
        if (const auto result = check_result(map_result); result != device_result::success)
        {
            staging_ = {};
            return result;
        }
        staging_size_ = grow;
        staging_mapped_ = mapped;
        return device_result::success;
    }

    winrt::com_ptr<ID3D12Resource> staging_;
    UINT64 staging_size_{};
    void *staging_mapped_{};
};
} // namespace corehost::d3d12ui

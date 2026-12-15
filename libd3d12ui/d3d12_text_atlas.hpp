#pragma once

#include "d3d12_descriptor_allocator.hpp"
#include "d3d12_descriptor_heap.hpp"
#include "d3d12_frame_recorder.hpp"
#include "d3d12_texture_upload.hpp"
#include "d3d12_upload_arena.hpp"
#include "libinterop/image_geometry.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include <cassert>
#include <cstdint>
#include <span>

namespace corehost::d3d12ui
{
// Owns the two text atlas textures and their SRV slots. It records updates
// through the frame recorder; descriptor slots are allocated from a shared
// heap and never owned by a pipeline.
class d3d12_text_atlas final
{
  public:
    d3d12_text_atlas() = default;
    d3d12_text_atlas(const d3d12_text_atlas &) = delete;
    d3d12_text_atlas &operator=(const d3d12_text_atlas &) = delete;

    // Text descriptors are reserved during renderer creation, before any image
    // upload can consume the shared descriptor pool. Uploads only reuse these
    // fixed slots.
    device_result reserve_descriptors(d3d12_descriptor_allocator &allocator)
    {
        assert(!glyph_descriptor_valid_ && !color_descriptor_valid_);
        if (!allocator.allocate(glyph_descriptor_))
        {
            return device_result::failed;
        }
        if (!allocator.allocate(color_descriptor_))
        {
            allocator.release(glyph_descriptor_);
            return device_result::failed;
        }
        glyph_descriptor_valid_ = true;
        color_descriptor_valid_ = true;
        return device_result::success;
    }

    device_result upload_text(ID3D12Device *device, d3d12_frame_recorder &recorder, d3d12_texture_uploader &uploader,
                              d3d12_upload_arena &arena, d3d12_descriptor_heap &heap,
                              std::span<const std::uint8_t> alpha, interop::texture_extent size)
    {
        assert(glyph_descriptor_valid_);
        bool reused = false;
        const auto result =
            uploader.upload(device, recorder, arena, DXGI_FORMAT_R8_UNORM, 1, alpha, size, glyph_texture_, reused);
        if (result != device_result::success)
        {
            return result;
        }
        if (!reused)
        {
            write_srv(device, heap, glyph_descriptor_, glyph_texture_.get(), DXGI_FORMAT_R8_UNORM);
        }
        return device_result::success;
    }

    device_result upload_color(ID3D12Device *device, d3d12_frame_recorder &recorder, d3d12_texture_uploader &uploader,
                               d3d12_upload_arena &arena, d3d12_descriptor_heap &heap,
                               std::span<const std::uint8_t> rgba, interop::texture_extent size)
    {
        assert(color_descriptor_valid_);
        bool reused = false;
        const auto result =
            uploader.upload(device, recorder, arena, DXGI_FORMAT_R8G8B8A8_UNORM, 4, rgba, size, color_texture_, reused);
        if (result != device_result::success)
        {
            return result;
        }
        if (!reused)
        {
            write_srv(device, heap, color_descriptor_, color_texture_.get(), DXGI_FORMAT_R8G8B8A8_UNORM);
        }
        return device_result::success;
    }

    [[nodiscard]] bool glyph_descriptor(UINT &index) const noexcept
    {
        if (!glyph_descriptor_valid_ || !glyph_texture_)
        {
            return false;
        }
        index = glyph_descriptor_;
        return true;
    }

    [[nodiscard]] bool color_descriptor(UINT &index) const noexcept
    {
        if (!color_descriptor_valid_ || !color_texture_)
        {
            return false;
        }
        index = color_descriptor_;
        return true;
    }

    void reset() noexcept
    {
        glyph_texture_ = {};
        color_texture_ = {};
        glyph_descriptor_valid_ = false;
        color_descriptor_valid_ = false;
    }

  private:
    static void write_srv(ID3D12Device *device, d3d12_descriptor_heap &heap, UINT index, ID3D12Resource *texture,
                          DXGI_FORMAT format) noexcept
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = format;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        device->CreateShaderResourceView(texture, &srv, heap.cpu_handle(index));
    }

    winrt::com_ptr<ID3D12Resource> glyph_texture_;
    winrt::com_ptr<ID3D12Resource> color_texture_;
    UINT glyph_descriptor_{};
    UINT color_descriptor_{};
    bool glyph_descriptor_valid_{};
    bool color_descriptor_valid_{};
};
} // namespace corehost::d3d12ui

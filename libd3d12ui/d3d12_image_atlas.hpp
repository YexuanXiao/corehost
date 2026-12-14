#pragma once

#include "d3d12_descriptor_allocator.hpp"
#include "d3d12_descriptor_heap.hpp"
#include "d3d12_frame_recorder.hpp"
#include "d3d12_texture_upload.hpp"
#include "d3d12_upload_arena.hpp"
#include "utility/log.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include <cassert>
#include <cstdint>
#include <flat_map>
#include <span>

namespace corehost::d3d12ui
{
// Owns dynamic image textures and their SRV slots. Texture lifetime is bounded
// by the single-frame queue: uploads and removals happen while the frame is
// open, after the previous frame's fence has completed.
class d3d12_image_atlas final
{
  public:
    d3d12_image_atlas() = default;
    d3d12_image_atlas(const d3d12_image_atlas &) = delete;
    d3d12_image_atlas &operator=(const d3d12_image_atlas &) = delete;

    device_result upload(ID3D12Device *device, d3d12_frame_recorder &recorder, d3d12_texture_uploader &uploader,
                         d3d12_upload_arena &arena, d3d12_descriptor_heap &heap, d3d12_descriptor_allocator &allocator,
                         std::uint32_t texture_id, std::span<const std::uint8_t> rgba, interop::image_extent size)
    {
        if (size.width == 0 || size.height == 0 ||
            rgba.size() < static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height) * 4)
        {
            return device_result::failed;
        }

        auto found = textures_.find(texture_id);
        const bool existing = found != textures_.end();
        UINT descriptor_index{};
        if (existing)
        {
            descriptor_index = found->second.descriptor_index;
        }
        else if (!allocator.allocate(descriptor_index))
        {
            LOG2("image texture atlas full");
            return device_result::failed;
        }

        winrt::com_ptr<ID3D12Resource> texture;
        if (existing)
        {
            texture = found->second.texture;
        }
        bool reused = false;
        const auto upload_result = uploader.upload(device, recorder, arena, DXGI_FORMAT_R8G8B8A8_UNORM, 4, rgba,
                                                   interop::texture_extent{size.width, size.height}, texture, reused);
        if (upload_result != device_result::success)
        {
            if (!existing)
            {
                allocator.release(descriptor_index);
            }
            return upload_result;
        }

        if (!reused)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Texture2D.MipLevels = 1;
            device->CreateShaderResourceView(texture.get(), &srv, heap.cpu_handle(descriptor_index));
            textures_.insert_or_assign(texture_id, image_texture{std::move(texture), descriptor_index});
            LOG2("image upload id=%u size=%ux%u descriptor=%u", texture_id, size.width, size.height, descriptor_index);
        }
        return device_result::success;
    }

    void remove(std::uint32_t texture_id, d3d12_descriptor_allocator &allocator)
    {
        const auto found = textures_.find(texture_id);
        if (found == textures_.end())
        {
            return;
        }
        allocator.release(found->second.descriptor_index);
        textures_.erase(found);
    }

    [[nodiscard]] bool descriptor_of(std::uint32_t texture_id, UINT &descriptor_index) const noexcept
    {
        const auto found = textures_.find(texture_id);
        if (found == textures_.end())
        {
            return false;
        }
        descriptor_index = found->second.descriptor_index;
        return true;
    }

    void reset() noexcept
    {
        textures_.clear();
    }

  private:
    struct image_texture
    {
        winrt::com_ptr<ID3D12Resource> texture;
        UINT descriptor_index{};
    };

    std::flat_map<std::uint32_t, image_texture> textures_;
};
} // namespace corehost::d3d12ui

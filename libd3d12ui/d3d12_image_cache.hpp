#pragma once

#include "d3d12_command_context.hpp"
#include "d3d12_texture_upload.hpp"
#include "utility/log.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include <array>
#include <cassert>
#include <cstdint>
#include <flat_map>
#include <span>
#include <vector>

namespace corehost::d3d12ui
{
class d3d12_image_cache
{
  public:
    d3d12_image_cache() = default;
    d3d12_image_cache(const d3d12_image_cache &) = delete;
    d3d12_image_cache &operator=(const d3d12_image_cache &) = delete;

    device_result upload(ID3D12Device *device, d3d12_command_context &commands, d3d12_texture_uploader &uploader,
                         std::uint32_t texture_id, std::span<const std::uint8_t> rgba, interop::image_extent size)
    {
        if (size.width == 0 || size.height == 0 ||
            rgba.size() < static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height) * 4)
        {
            return device_result::failed;
        }

        if (srv_heap_ == nullptr)
        {
            D3D12_DESCRIPTOR_HEAP_DESC heap_desc{};
            heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            heap_desc.NumDescriptors = srv_capacity;
            heap_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            if (const auto result =
                    check_result(device->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(srv_heap_.put())));
                result != device_result::success)
            {
                return result;
            }
            srv_size_ = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        }

        auto found = textures_.find(texture_id);
        const bool existing = found != textures_.end();
        UINT descriptor_index{};
        if (existing)
        {
            descriptor_index = found->second.descriptor_index;
        }
        else
        {
            if (!free_descriptors_.empty())
            {
                descriptor_index = free_descriptors_.back();
                free_descriptors_.pop_back();
            }
            else if (next_descriptor_ < srv_capacity)
            {
                descriptor_index = next_descriptor_++;
            }
            else
            {
                LOG2("image texture atlas full");
                return device_result::failed;
            }
        }

        const auto release_descriptor = [&]() {
            if (!existing)
            {
                free_descriptors_.push_back(descriptor_index);
            }
        };

        winrt::com_ptr<ID3D12Resource> texture;
        if (existing)
        {
            texture = found->second.texture;
        }
        bool reused = false;
        const auto upload_result = uploader.upload(device, commands, DXGI_FORMAT_R8G8B8A8_UNORM, 4, rgba,
                                                   interop::texture_extent{size.width, size.height}, texture, reused);
        if (upload_result != device_result::success)
        {
            release_descriptor();
            return upload_result;
        }

        if (!reused)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Texture2D.MipLevels = 1;
            auto handle = srv_heap_->GetCPUDescriptorHandleForHeapStart();
            handle.ptr += static_cast<SIZE_T>(descriptor_index) * srv_size_;
            device->CreateShaderResourceView(texture.get(), &srv, handle);
            textures_.insert_or_assign(texture_id, image_texture{std::move(texture), descriptor_index});
            LOG2("image upload id=%u size=%ux%u descriptor=%u", texture_id, size.width, size.height, descriptor_index);
        }
        return device_result::success;
    }

    void remove(std::uint32_t texture_id)
    {
        const auto found = textures_.find(texture_id);
        if (found == textures_.end())
        {
            return;
        }
        free_descriptors_.push_back(found->second.descriptor_index);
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

    [[nodiscard]] ID3D12DescriptorHeap *srv_heap() const noexcept
    {
        return srv_heap_.get();
    }

    [[nodiscard]] UINT srv_increment() const noexcept
    {
        return srv_size_;
    }

    void reset() noexcept
    {
        textures_.clear();
        free_descriptors_.clear();
        next_descriptor_ = 0;
        srv_size_ = 0;
        srv_heap_ = {};
    }

  private:
    struct image_texture
    {
        winrt::com_ptr<ID3D12Resource> texture;
        UINT descriptor_index{};
    };

    static constexpr UINT srv_capacity = 1024;
    winrt::com_ptr<ID3D12DescriptorHeap> srv_heap_;
    UINT srv_size_{};
    UINT next_descriptor_{};
    std::vector<UINT> free_descriptors_;
    std::flat_map<std::uint32_t, image_texture> textures_;
};
} // namespace corehost::d3d12ui

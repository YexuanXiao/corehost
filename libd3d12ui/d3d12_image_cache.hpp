#pragma once

#include "d3d12_pipelines.hpp"
#include "d3d12_command_context.hpp"
#include "d3d12_quad_types.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <flat_map>
#include <functional>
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

    void set_quads(std::span<const image_quad> quads)
    {
        quads_.assign(quads.begin(), quads.end());
    }

    device_result upload(ID3D12Device *device, d3d12_command_context &commands, std::uint32_t texture_id,
                         std::span<const std::uint8_t> rgba, UINT width, UINT height)
    {
        if (width == 0 || height == 0 ||
            rgba.size() < static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4)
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
        UINT descriptor_index{};
        if (found != textures_.end())
        {
            descriptor_index = found->second.descriptor_index;
            found->second.texture = {};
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

        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC resource_desc{};
        resource_desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        resource_desc.Width = width;
        resource_desc.Height = height;
        resource_desc.DepthOrArraySize = 1;
        resource_desc.MipLevels = 1;
        resource_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        resource_desc.SampleDesc.Count = 1;
        winrt::com_ptr<ID3D12Resource> texture;
        if (const auto result = check_result(
                device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &resource_desc,
                                                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(texture.put())));
            result != device_result::success)
        {
            return result;
        }

        const auto row_pitch = width * 4;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        footprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        footprint.Footprint.Width = width;
        footprint.Footprint.Height = height;
        footprint.Footprint.Depth = 1;
        footprint.Footprint.RowPitch = row_pitch;
        D3D12_RESOURCE_DESC upload_desc{};
        upload_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        upload_desc.Width = static_cast<UINT64>(row_pitch) * height;
        upload_desc.Height = 1;
        upload_desc.DepthOrArraySize = 1;
        upload_desc.MipLevels = 1;
        upload_desc.SampleDesc.Count = 1;
        upload_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES upload_heap{};
        upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        winrt::com_ptr<ID3D12Resource> upload;
        if (const auto result = check_result(device->CreateCommittedResource(
                &upload_heap, D3D12_HEAP_FLAG_NONE, &upload_desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                IID_PPV_ARGS(upload.put())));
            result != device_result::success)
        {
            return result;
        }

        void *mapped{};
        if (const auto result = check_result(upload->Map(0, nullptr, &mapped)); result != device_result::success)
        {
            return result;
        }
        auto *destination = static_cast<std::uint8_t *>(mapped);
        std::memcpy(destination, rgba.data(), static_cast<std::size_t>(row_pitch) * height);
        upload->Unmap(0, nullptr);

        D3D12_TEXTURE_COPY_LOCATION destination_location{};
        destination_location.pResource = texture.get();
        destination_location.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        destination_location.SubresourceIndex = 0;
        D3D12_TEXTURE_COPY_LOCATION source_location{};
        source_location.pResource = upload.get();
        source_location.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        source_location.PlacedFootprint = footprint;
        const auto record_result = commands.record([&](ID3D12GraphicsCommandList *command_list) {
            command_list->CopyTextureRegion(&destination_location, 0, 0, 0, &source_location, nullptr);
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = texture.get();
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
        if (const auto result = commands.wait(); result != device_result::success)
        {
            return result;
        }

        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        auto handle = srv_heap_->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += static_cast<SIZE_T>(descriptor_index) * srv_size_;
        device->CreateShaderResourceView(texture.get(), &srv, handle);

        textures_.insert_or_assign(texture_id, image_texture{std::move(texture), descriptor_index});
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

    void draw(ID3D12GraphicsCommandList *command_list, UINT width, UINT height, const d3d12_pipelines &pipelines,
              float contrast, const std::array<float, 4> &gamma_ratios) const
    {
        if (quads_.empty())
        {
            return;
        }
        // 有 quad 就说明至少有一张图上传成功过：grid painter 只在
        // glyphs_.has_image() 为真时才加入 quad，而该标志只在 upload 成功后设置，
        // upload 内部会先创建 srv_heap_。reset() 又把两者一起清空，所以这里的堆
        // 必然有效，不需要空指针分支。
        assert(srv_heap_ != nullptr);
        pipelines.bind_external_texture(command_list, srv_heap_.get(), contrast, gamma_ratios);
        const auto scale_x = 2.0f / static_cast<float>(width);
        const auto scale_y = 2.0f / static_cast<float>(height);
        for (const auto &image : quads_)
        {
            const auto found = textures_.find(image.texture_id);
            if (found == textures_.end())
            {
                continue;
            }
            auto descriptor = srv_heap_->GetGPUDescriptorHandleForHeapStart();
            descriptor.ptr += static_cast<SIZE_T>(found->second.descriptor_index) * srv_size_;
            command_list->SetGraphicsRootDescriptorTable(1, descriptor);
            const auto &quad = image.quad;
            const float constants[12] = {
                quad.x * scale_x - 1.0f,
                1.0f - quad.y * scale_y,
                quad.width * scale_x,
                -quad.height * scale_y,
                quad.u0,
                quad.v0,
                quad.u1,
                quad.v1,
                quad.r,
                quad.g,
                quad.b,
                quad.a,
            };
            command_list->SetGraphicsRoot32BitConstants(0, 12, constants, 0);
            command_list->DrawInstanced(4, 1, 0, 0);
        }
    }

    void reset() noexcept
    {
        quads_.clear();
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
    std::vector<image_quad> quads_;
};
} // namespace corehost::d3d12ui

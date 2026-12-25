#pragma once

#include "d3d12_quad_types.hpp"
#include "d3d12_result.hpp"
#include "d3d12_upload_arena.hpp"

#include <Windows.h>
#include <d3d12.h>

#include <cassert>
#include <cstddef>
#include <cstring>
#include <limits>
#include <span>
#include <vector>

namespace corehost::d3d12ui
{
// Converts pixel-space cached text quads into per-instance clip-space data in
// the frame upload arena and exposes one vertex buffer view per layer.
class d3d12_quad_buffer final
{
  public:
    using layer_span = std::span<const text_quad>;

    device_result upload(ID3D12Device &device, d3d12_upload_arena &arena, std::span<const layer_span> layers,
                         float width, float height)
    {
        assert(width > 0.0f && height > 0.0f);
        std::size_t count = 0;
        for (const auto layer : layers)
        {
            count += layer.size();
        }
        views_.clear();
        layer_count_ = layers.size();
        if (count == 0)
        {
            return device_result::success;
        }
        assert(count <= std::numeric_limits<UINT>::max() / sizeof(text_quad));
        const auto bytes = count * sizeof(text_quad);
        d3d12_upload_arena::allocation allocation;
        if (const auto result = arena.allocate(device, bytes, alignof(text_quad), allocation);
            result != device_result::success)
        {
            return result;
        }
        const auto scale_x = 2.0f / width;
        const auto scale_y = 2.0f / height;
        auto *destination = allocation.mapped;
        std::uint64_t offset = 0;
        views_.reserve(layers.size());
        for (const auto layer : layers)
        {
            D3D12_VERTEX_BUFFER_VIEW view{};
            const auto layer_bytes = layer.size() * sizeof(text_quad);
            view.BufferLocation = allocation.gpu_address + offset;
            view.SizeInBytes = static_cast<UINT>(layer_bytes);
            view.StrideInBytes = sizeof(text_quad);
            views_.push_back(view);
            for (const auto &quad : layer)
            {
                text_quad instance = quad;
                instance.x = quad.x * scale_x - 1.0f;
                instance.y = 1.0f - quad.y * scale_y;
                instance.width = quad.width * scale_x;
                instance.height = -quad.height * scale_y;
                std::memcpy(destination, &instance, sizeof(instance));
                destination += sizeof(instance);
            }
            offset += layer_bytes;
        }
        return device_result::success;
    }

    [[nodiscard]] std::span<const D3D12_VERTEX_BUFFER_VIEW> views() const noexcept
    {
        return views_;
    }

    [[nodiscard]] std::size_t layer_count() const noexcept
    {
        return layer_count_;
    }

    void reset() noexcept
    {
        views_.clear();
        layer_count_ = 0;
    }

  private:
    std::vector<D3D12_VERTEX_BUFFER_VIEW> views_;
    std::size_t layer_count_{};
};
} // namespace corehost::d3d12ui

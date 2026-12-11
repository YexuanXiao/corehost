#pragma once

#include "d3d12_image_cache.hpp"
#include "d3d12_pipelines.hpp"
#include "d3d12_quad_types.hpp"
#include "utility/log.hpp"

#include <Windows.h>
#include <d3d12.h>

#include <array>
#include <cassert>
#include <cstdint>
#include <span>

namespace corehost::d3d12ui
{
// Draw image quads from a borrowed frame span. The image store owns textures
// and SRVs; this function only encodes the draw list.
inline void draw_image_quads(ID3D12GraphicsCommandList *command_list, UINT width, UINT height,
                             const d3d12_pipelines &pipelines, const d3d12_image_cache &images,
                             std::span<const image_quad> quads, float contrast,
                             const std::array<float, 4> &gamma_ratios)
{
    if (quads.empty())
    {
        return;
    }

    auto *heap = images.srv_heap();
    assert(heap != nullptr);
    if (heap == nullptr)
    {
        return;
    }
    pipelines.bind_external_texture(command_list, heap, contrast, gamma_ratios);
    const auto scale_x = 2.0f / static_cast<float>(width);
    const auto scale_y = 2.0f / static_cast<float>(height);
    for (const auto &image : quads)
    {
        UINT descriptor_index{};
        if (!images.descriptor_of(image.texture_id, descriptor_index))
        {
            LOG2("image quad missing texture id=%u", image.texture_id);
            continue;
        }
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
        auto descriptor = heap->GetGPUDescriptorHandleForHeapStart();
        descriptor.ptr += static_cast<SIZE_T>(descriptor_index) * images.srv_increment();
        command_list->SetGraphicsRootDescriptorTable(1, descriptor);
        command_list->DrawInstanced(4, 1, 0, 0);
    }
}
} // namespace corehost::d3d12ui

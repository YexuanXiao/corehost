#pragma once

#include "color_ps.hpp"
#include "color_vs.hpp"
#include "d3d12_descriptor_heap.hpp"
#include "d3d12_frame_recorder.hpp"
#include "d3d12_image_atlas.hpp"
#include "d3d12_pipeline_state.hpp"
#include "d3d12_quad_types.hpp"
#include "d3d12_root_signature.hpp"
#include "utility/log.hpp"

#include <Windows.h>
#include <d3d12.h>

#include <array>
#include <cassert>
#include <cstdint>
#include <iterator>
#include <span>

namespace corehost::d3d12ui
{
// Color/image pipeline. It keeps the original per-quad color path and image
// path, but owns its own root signature and PSO and uses the shared SRV heap.
class d3d12_image_pipeline final
{
  public:
    d3d12_image_pipeline() = default;
    d3d12_image_pipeline(const d3d12_image_pipeline &) = delete;
    d3d12_image_pipeline &operator=(const d3d12_image_pipeline &) = delete;

    device_result initialize(ID3D12Device *device)
    {
        assert(device != nullptr);
        D3D12_DESCRIPTOR_RANGE srv_range{};
        srv_range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srv_range.NumDescriptors = 1;
        srv_range.BaseShaderRegister = 0;
        srv_range.RegisterSpace = 0;
        srv_range.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

        D3D12_ROOT_PARAMETER parameters[3]{};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[0].Constants.ShaderRegister = 0;
        parameters[0].Constants.RegisterSpace = 0;
        parameters[0].Constants.Num32BitValues = 12;
        parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[1].DescriptorTable.NumDescriptorRanges = 1;
        parameters[1].DescriptorTable.pDescriptorRanges = &srv_range;
        parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[2].Constants.ShaderRegister = 1;
        parameters[2].Constants.RegisterSpace = 0;
        parameters[2].Constants.Num32BitValues = 8;
        parameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        sampler.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
        sampler.MinLOD = 0.0f;
        sampler.MaxLOD = 3.402823466e+38f;
        sampler.ShaderRegister = 0;
        sampler.RegisterSpace = 0;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_ROOT_SIGNATURE_DESC signature_desc{};
        signature_desc.NumParameters = static_cast<UINT>(std::size(parameters));
        signature_desc.pParameters = parameters;
        signature_desc.NumStaticSamplers = 1;
        signature_desc.pStaticSamplers = &sampler;
        signature_desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        if (const auto result = root_signature_.initialize(device, signature_desc); result != device_result::success)
        {
            return result;
        }

        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline_desc{};
        pipeline_desc.pRootSignature = root_signature_.get();
        pipeline_desc.VS = {color_vertex_shader, sizeof(color_vertex_shader)};
        pipeline_desc.PS = {color_pixel_shader, sizeof(color_pixel_shader)};
        pipeline_desc.BlendState.RenderTarget[0].BlendEnable = TRUE;
        pipeline_desc.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
        pipeline_desc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        pipeline_desc.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
        pipeline_desc.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
        pipeline_desc.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        pipeline_desc.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
        pipeline_desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pipeline_desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pipeline_desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pipeline_desc.RasterizerState.DepthClipEnable = TRUE;
        pipeline_desc.DepthStencilState.DepthEnable = FALSE;
        pipeline_desc.DepthStencilState.StencilEnable = FALSE;
        pipeline_desc.SampleMask = UINT_MAX;
        pipeline_desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline_desc.NumRenderTargets = 1;
        pipeline_desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        pipeline_desc.SampleDesc.Count = 1;
        return pipeline_state_.initialize(device, pipeline_desc);
    }

    void draw_color(d3d12_frame_recorder &recorder, d3d12_descriptor_heap &heap, UINT descriptor_index,
                    std::span<const text_quad> quads, UINT width, UINT height, float contrast,
                    const std::array<float, 4> &gamma_ratios) const
    {
        if (quads.empty())
        {
            return;
        }
        bind(recorder, heap, descriptor_index, contrast, gamma_ratios);
        auto *command_list = recorder.command_list();
        for (const auto &quad : quads)
        {
            set_quad_constants(command_list, quad, width, height);
            command_list->DrawInstanced(4, 1, 0, 0);
        }
    }

    void draw_images(d3d12_frame_recorder &recorder, d3d12_descriptor_heap &heap, const d3d12_image_atlas &images,
                     std::span<const image_quad> quads, UINT width, UINT height, float contrast,
                     const std::array<float, 4> &gamma_ratios) const
    {
        if (quads.empty())
        {
            return;
        }
        bind_for_table(recorder, heap, contrast, gamma_ratios);
        auto *command_list = recorder.command_list();
        for (const auto &image : quads)
        {
            UINT descriptor_index{};
            if (!images.descriptor_of(image.texture_id, descriptor_index))
            {
                LOG2("image quad missing texture id=%u", image.texture_id);
                continue;
            }
            command_list->SetGraphicsRootDescriptorTable(1, heap.gpu_handle(descriptor_index));
            set_quad_constants(command_list, image.quad, width, height);
            command_list->DrawInstanced(4, 1, 0, 0);
        }
    }

    void reset() noexcept
    {
        pipeline_state_.reset();
        root_signature_.reset();
    }

  private:
    void bind(d3d12_frame_recorder &recorder, d3d12_descriptor_heap &heap, UINT descriptor_index, float contrast,
              const std::array<float, 4> &gamma_ratios) const
    {
        bind_for_table(recorder, heap, contrast, gamma_ratios);
        recorder.command_list()->SetGraphicsRootDescriptorTable(1, heap.gpu_handle(descriptor_index));
    }

    void bind_for_table(d3d12_frame_recorder &recorder, d3d12_descriptor_heap &heap, float contrast,
                        const std::array<float, 4> &gamma_ratios) const
    {
        auto *command_list = recorder.command_list();
        ID3D12DescriptorHeap *heaps[]{heap.get()};
        command_list->SetDescriptorHeaps(1, heaps);
        command_list->SetGraphicsRootSignature(root_signature_.get());
        command_list->SetPipelineState(pipeline_state_.get());
        const float constants[8] = {
            gamma_ratios[0], gamma_ratios[1], gamma_ratios[2], gamma_ratios[3], contrast, 0.0f, 0.0f, 0.0f};
        command_list->SetGraphicsRoot32BitConstants(2, 8, constants, 0);
        command_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    }

    static void set_quad_constants(ID3D12GraphicsCommandList *command_list, const text_quad &quad, UINT width,
                                   UINT height) noexcept
    {
        const auto scale_x = 2.0f / static_cast<float>(width);
        const auto scale_y = 2.0f / static_cast<float>(height);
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
    }

    d3d12_root_signature root_signature_;
    d3d12_pipeline_state pipeline_state_;
};
} // namespace corehost::d3d12ui

#pragma once

#include "d3d12_descriptor_heap.hpp"
#include "d3d12_frame_recorder.hpp"
#include "d3d12_pipeline_state.hpp"
#include "d3d12_quad_types.hpp"
#include "d3d12_root_signature.hpp"
#include "text_ps.hpp"
#include "text_vs.hpp"

#include <Windows.h>
#include <d3d12.h>

#include <array>
#include <cassert>
#include <iterator>

namespace corehost::d3d12ui
{
// Glyph pipeline: root signature (SRV + correction), batched per-instance
// vertex shader, and the PSO. Descriptor heaps and textures are owned elsewhere.
class d3d12_text_pipeline final
{
  public:
    d3d12_text_pipeline() = default;
    d3d12_text_pipeline(const d3d12_text_pipeline &) = delete;
    d3d12_text_pipeline &operator=(const d3d12_text_pipeline &) = delete;

    device_result initialize(ID3D12Device *device)
    {
        assert(device != nullptr);
        D3D12_DESCRIPTOR_RANGE srv_range{};
        srv_range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srv_range.NumDescriptors = 1;
        srv_range.BaseShaderRegister = 0;
        srv_range.RegisterSpace = 0;
        srv_range.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

        D3D12_ROOT_PARAMETER parameters[2]{};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[0].DescriptorTable.NumDescriptorRanges = 1;
        parameters[0].DescriptorTable.pDescriptorRanges = &srv_range;
        parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[1].Constants.ShaderRegister = 1;
        parameters[1].Constants.RegisterSpace = 0;
        parameters[1].Constants.Num32BitValues = 8;
        parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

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

        const D3D12_INPUT_ELEMENT_DESC input_elements[]{
            {.SemanticName = "RECT",
             .SemanticIndex = 0,
             .Format = DXGI_FORMAT_R32G32B32A32_FLOAT,
             .InputSlot = 0,
             .AlignedByteOffset = 0,
             .InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,
             .InstanceDataStepRate = 1},
            {.SemanticName = "UV_RECT",
             .SemanticIndex = 0,
             .Format = DXGI_FORMAT_R32G32B32A32_FLOAT,
             .InputSlot = 0,
             .AlignedByteOffset = 16,
             .InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,
             .InstanceDataStepRate = 1},
            {.SemanticName = "TINT",
             .SemanticIndex = 0,
             .Format = DXGI_FORMAT_R32G32B32A32_FLOAT,
             .InputSlot = 0,
             .AlignedByteOffset = 32,
             .InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,
             .InstanceDataStepRate = 1},
        };

        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline_desc{};
        pipeline_desc.pRootSignature = root_signature_.get();
        pipeline_desc.VS = {text_vertex_shader, sizeof(text_vertex_shader)};
        pipeline_desc.PS = {text_pixel_shader, sizeof(text_pixel_shader)};
        pipeline_desc.InputLayout = {input_elements, static_cast<UINT>(std::size(input_elements))};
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

    void draw(d3d12_frame_recorder &recorder, d3d12_descriptor_heap &heap, UINT descriptor_index,
              const D3D12_VERTEX_BUFFER_VIEW &instances, UINT instance_count, float contrast,
              const std::array<float, 4> &gamma_ratios) const
    {
        assert(instance_count != 0);
        auto *command_list = recorder.command_list();
        ID3D12DescriptorHeap *heaps[]{heap.get()};
        command_list->SetDescriptorHeaps(1, heaps);
        command_list->SetGraphicsRootSignature(root_signature_.get());
        command_list->SetPipelineState(pipeline_state_.get());
        command_list->SetGraphicsRootDescriptorTable(0, heap.gpu_handle(descriptor_index));
        const float constants[8] = {
            gamma_ratios[0], gamma_ratios[1], gamma_ratios[2], gamma_ratios[3], contrast, 0.0f, 0.0f, 0.0f};
        command_list->SetGraphicsRoot32BitConstants(1, 8, constants, 0);
        command_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        command_list->IASetVertexBuffers(0, 1, &instances);
        command_list->DrawInstanced(4, instance_count, 0, 0);
    }

    void reset() noexcept
    {
        pipeline_state_.reset();
        root_signature_.reset();
    }

  private:
    d3d12_root_signature root_signature_;
    d3d12_pipeline_state pipeline_state_;
};
} // namespace corehost::d3d12ui

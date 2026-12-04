#pragma once

#include "d3d12_result.hpp"
#include "color_ps.hpp"
#include "text_ps.hpp"
#include "text_vs.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <winrt/base.h>

#include <array>

namespace corehost::d3d12ui
{
// Root signature、PSO 与描述符堆的持有者。它不做任何缓存决策——名字里的
// pipeline/texture 指的是它持有的 D3D12 资源，不是命中/未命中的缓存。
class d3d12_pipelines
{
  public:
    d3d12_pipelines() = default;
    d3d12_pipelines(const d3d12_pipelines &) = delete;
    d3d12_pipelines &operator=(const d3d12_pipelines &) = delete;

    device_result initialize(ID3D12Device *device)
    {
        device_.copy_from(device);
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
        signature_desc.NumParameters = 3;
        signature_desc.pParameters = parameters;
        signature_desc.NumStaticSamplers = 1;
        signature_desc.pStaticSamplers = &sampler;
        signature_desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

        winrt::com_ptr<ID3DBlob> signature;
        winrt::com_ptr<ID3DBlob> error;
        if (const auto result = check_result(::D3D12SerializeRootSignature(
                &signature_desc, D3D_ROOT_SIGNATURE_VERSION_1, signature.put(), error.put()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(device->CreateRootSignature(
                0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(root_signature_.put())));
            result != device_result::success)
        {
            return result;
        }

        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline_desc{};
        pipeline_desc.pRootSignature = root_signature_.get();
        pipeline_desc.VS = {text_vertex_shader, sizeof(text_vertex_shader)};
        pipeline_desc.PS = {text_pixel_shader, sizeof(text_pixel_shader)};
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
        if (const auto result =
                check_result(device->CreateGraphicsPipelineState(&pipeline_desc, IID_PPV_ARGS(text_pipeline_.put())));
            result != device_result::success)
        {
            return result;
        }

        D3D12_DESCRIPTOR_HEAP_DESC heap_desc{};
        heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap_desc.NumDescriptors = 1;
        heap_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (const auto result =
                check_result(device->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(texture_heap_.put())));
            result != device_result::success)
        {
            return result;
        }

        auto color_desc = pipeline_desc;
        color_desc.PS = {color_pixel_shader, sizeof(color_pixel_shader)};
        if (const auto result =
                check_result(device->CreateGraphicsPipelineState(&color_desc, IID_PPV_ARGS(color_pipeline_.put())));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(device->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(color_heap_.put())));
            result != device_result::success)
        {
            return result;
        }
        return device_result::success;
    }

    void bind_text(ID3D12GraphicsCommandList *command_list, float contrast,
                   const std::array<float, 4> &gamma_ratios) const
    {
        bind(command_list, text_pipeline_.get(), texture_heap_.get(), contrast, gamma_ratios);
    }

    void bind_color(ID3D12GraphicsCommandList *command_list, float contrast,
                    const std::array<float, 4> &gamma_ratios) const
    {
        bind(command_list, color_pipeline_.get(), color_heap_.get(), contrast, gamma_ratios);
    }

    void bind_external_texture(ID3D12GraphicsCommandList *command_list, ID3D12DescriptorHeap *heap, float contrast,
                               const std::array<float, 4> &gamma_ratios) const
    {
        // The external image texture is RGBA8, not the R8 glyph atlas. The
        // text shader samples R8 and tinted it with the quad color, which
        // turned every Sixel image into a white block.
        bind(command_list, color_pipeline_.get(), heap, contrast, gamma_ratios);
    }

    void write_text_srv(ID3D12Resource *texture) const
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R8_UNORM;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        device_->CreateShaderResourceView(texture, &srv, texture_heap_->GetCPUDescriptorHandleForHeapStart());
    }

    void write_color_srv(ID3D12Resource *texture) const
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        device_->CreateShaderResourceView(texture, &srv, color_heap_->GetCPUDescriptorHandleForHeapStart());
    }
    void reset() noexcept
    {
        color_heap_ = {};
        texture_heap_ = {};
        color_pipeline_ = {};
        text_pipeline_ = {};
        root_signature_ = {};
        device_ = {};
    }

  private:
    void bind(ID3D12GraphicsCommandList *command_list, ID3D12PipelineState *pipeline, ID3D12DescriptorHeap *heap,
              float contrast, const std::array<float, 4> &gamma_ratios) const
    {
        ID3D12DescriptorHeap *heaps[] = {heap};
        command_list->SetDescriptorHeaps(1, heaps);
        command_list->SetGraphicsRootSignature(root_signature_.get());
        command_list->SetPipelineState(pipeline);
        command_list->SetGraphicsRootDescriptorTable(1, heap->GetGPUDescriptorHandleForHeapStart());
        const float constants[8] = {
            gamma_ratios[0], gamma_ratios[1], gamma_ratios[2], gamma_ratios[3], contrast, 0.0f, 0.0f, 0.0f};
        command_list->SetGraphicsRoot32BitConstants(2, 8, constants, 0);
        command_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    }

    winrt::com_ptr<ID3D12Device> device_;
    winrt::com_ptr<ID3D12RootSignature> root_signature_;
    winrt::com_ptr<ID3D12PipelineState> text_pipeline_;
    winrt::com_ptr<ID3D12PipelineState> color_pipeline_;
    winrt::com_ptr<ID3D12DescriptorHeap> texture_heap_;
    winrt::com_ptr<ID3D12DescriptorHeap> color_heap_;
};
} // namespace corehost::d3d12ui

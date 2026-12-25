#pragma once

#include "d3d12_result.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include <cassert>

namespace corehost::d3d12ui
{
class d3d12_pipeline_state final
{
  public:
    d3d12_pipeline_state() = default;
    d3d12_pipeline_state(const d3d12_pipeline_state &) = delete;
    d3d12_pipeline_state &operator=(const d3d12_pipeline_state &) = delete;

    device_result initialize(ID3D12Device &device, const D3D12_GRAPHICS_PIPELINE_STATE_DESC &desc)
    {
        if (const auto result =
                check_result(device.CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(pipeline_state_.put())));
            result != device_result::success)
        {
            return result;
        }
        return device_result::success;
    }

    [[nodiscard]] ID3D12PipelineState &get() const noexcept
    {
        assert(pipeline_state_ != nullptr);
        return *pipeline_state_;
    }

    void reset() noexcept
    {
        pipeline_state_ = {};
    }

  private:
    winrt::com_ptr<ID3D12PipelineState> pipeline_state_;
};
} // namespace corehost::d3d12ui

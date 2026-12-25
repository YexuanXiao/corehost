#pragma once

#include "d3d12_result.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include <cassert>

namespace corehost::d3d12ui
{
class d3d12_root_signature final
{
  public:
    d3d12_root_signature() = default;
    d3d12_root_signature(const d3d12_root_signature &) = delete;
    d3d12_root_signature &operator=(const d3d12_root_signature &) = delete;

    device_result initialize(ID3D12Device &device, const D3D12_ROOT_SIGNATURE_DESC &desc)
    {
        winrt::com_ptr<ID3DBlob> signature;
        winrt::com_ptr<ID3DBlob> error;
        if (const auto result = check_result(
                ::D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, signature.put(), error.put()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(device.CreateRootSignature(
                0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(root_signature_.put())));
            result != device_result::success)
        {
            return result;
        }
        return device_result::success;
    }

    [[nodiscard]] ID3D12RootSignature &get() const noexcept
    {
        assert(root_signature_ != nullptr);
        return *root_signature_;
    }

    void reset() noexcept
    {
        root_signature_ = {};
    }

  private:
    winrt::com_ptr<ID3D12RootSignature> root_signature_;
};
} // namespace corehost::d3d12ui

#pragma once

#include "d3d12_result.hpp"
#include "libconfig/config.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <winrt/base.h>

#include <cassert>

namespace corehost::d3d12ui
{
// Owns the D3D12 device independently of any window. A swap chain or
// composition target is created later against this device.
class d3d12_device final
{
  public:
    d3d12_device() = default;
    d3d12_device(const d3d12_device &) = delete;
    d3d12_device &operator=(const d3d12_device &) = delete;

    device_result initialize(const config::corehost_config &config)
    {
        if (!config.render.use_warp)
        {
            if (const auto result =
                    check_result(::D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(device_.put())));
                result != device_result::success)
            {
                return result;
            }
            return device_result::success;
        }

        winrt::com_ptr<IDXGIFactory4> factory;
        if (const auto result = check_result(::CreateDXGIFactory2(0, IID_PPV_ARGS(factory.put())));
            result != device_result::success)
        {
            return result;
        }

        winrt::com_ptr<IDXGIAdapter> warp_adapter;
        if (const auto result = check_result(factory->EnumWarpAdapter(IID_PPV_ARGS(warp_adapter.put())));
            result != device_result::success)
        {
            return result;
        }

        if (const auto result = check_result(
                ::D3D12CreateDevice(warp_adapter.get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(device_.put())));
            result != device_result::success)
        {
            return result;
        }
        return device_result::success;
    }

    [[nodiscard]] ID3D12Device &device() noexcept
    {
        assert(device_ != nullptr);
        return *device_;
    }

    void reset() noexcept
    {
        device_ = {};
    }

  private:
    winrt::com_ptr<ID3D12Device> device_;
};
} // namespace corehost::d3d12ui

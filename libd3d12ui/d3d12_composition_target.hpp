#pragma once

#include "d3d12_result.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <dcomp.h>
#include <dxgi1_6.h>
#include <winrt/base.h>

#include <cassert>

namespace corehost::d3d12ui
{
// Owns the DirectComposition device, target and visuals. It borrows the swap
// chain and does not own back buffers or the D3D12 device.
class d3d12_composition_target final
{
  public:
    d3d12_composition_target() = default;
    d3d12_composition_target(const d3d12_composition_target &) = delete;
    d3d12_composition_target &operator=(const d3d12_composition_target &) = delete;

    device_result initialize(HWND window, IDXGISwapChain3 *swapchain)
    {
        assert(window != nullptr && swapchain != nullptr);
        if (const auto result = check_result(
                ::DCompositionCreateDevice3(nullptr, __uuidof(IDCompositionDevice), dcomp_device_.put_void()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(dcomp_device_->CreateTargetForHwnd(window, TRUE, target_.put()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(dcomp_device_->CreateVisual(root_visual_.put()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(dcomp_device_->CreateVisual(content_visual_.put()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(content_visual_->SetContent(swapchain)); result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(root_visual_->AddVisual(content_visual_.get(), TRUE, nullptr));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(target_->SetRoot(root_visual_.get())); result != device_result::success)
        {
            return result;
        }
        return check_result(dcomp_device_->Commit());
    }

    void reset() noexcept
    {
        content_visual_ = {};
        root_visual_ = {};
        target_ = {};
        dcomp_device_ = {};
    }

  private:
    winrt::com_ptr<IDCompositionDevice> dcomp_device_;
    winrt::com_ptr<IDCompositionTarget> target_;
    winrt::com_ptr<IDCompositionVisual> root_visual_;
    winrt::com_ptr<IDCompositionVisual> content_visual_;
};
} // namespace corehost::d3d12ui

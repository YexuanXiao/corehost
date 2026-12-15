#pragma once

#include "d3d12_composition_target.hpp"
#include "d3d12_swapchain.hpp"
#include "libinterop/window_geometry.hpp"

#include <Windows.h>
#include <d3d12.h>

#include <cassert>
#include <limits>

namespace corehost::d3d12ui
{
// Binds the window's client size, composition swap chain and DirectComposition
// target. This is the only D3D12 presentation module that needs an HWND.
class d3d12_window_target final
{
  public:
    d3d12_window_target() = default;
    d3d12_window_target(const d3d12_window_target &) = delete;
    d3d12_window_target &operator=(const d3d12_window_target &) = delete;

    device_result initialize(HWND window, ID3D12Device *device, d3d12_command_queue &queue)
    {
        assert(window != nullptr && device != nullptr);
        RECT client{};
        if (::GetClientRect(window, &client) == FALSE)
        {
            winrt::throw_last_error();
        }
        const auto client_width = client.right - client.left;
        const auto client_height = client.bottom - client.top;
        assert(client_width > 0 && client_width <= std::numeric_limits<interop::window_dimension>::max());
        assert(client_height > 0 && client_height <= std::numeric_limits<interop::window_dimension>::max());
        const auto size = interop::window_extent{static_cast<interop::window_dimension>(client_width),
                                                 static_cast<interop::window_dimension>(client_height)};
        if (const auto result = swapchain_.initialize(device, queue, size); result != device_result::success)
        {
            return result;
        }
        return composition_.initialize(window, swapchain_.get());
    }

    device_result resize(interop::window_extent size)
    {
        return swapchain_.resize(size);
    }

    device_result begin_frame(ID3D12GraphicsCommandList *command_list, D3D12_CPU_DESCRIPTOR_HANDLE &rtv, UINT &index)
    {
        return swapchain_.begin_frame(command_list, rtv, index);
    }

    void end_frame(ID3D12GraphicsCommandList *command_list, UINT index)
    {
        swapchain_.end_frame(command_list, index);
    }

    device_result present(UINT index, const RECT *dirty)
    {
        return swapchain_.present(index, dirty);
    }

    void reset() noexcept
    {
        composition_.reset();
        swapchain_.reset();
    }

  private:
    d3d12_swapchain swapchain_;
    d3d12_composition_target composition_;
};
} // namespace corehost::d3d12ui

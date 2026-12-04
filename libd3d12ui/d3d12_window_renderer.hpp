#pragma once

#include <Windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dcomp.h>
#include <dxgi1_6.h>
#include <winrt/base.h>
#include "utility/log.hpp"
#include "win32/event.hpp"
#include "color_ps.hpp"
#include "text_ps.hpp"
#include "text_vs.hpp"
#include "d3d12_result.hpp"
#include "d3d12_composition_layers.hpp"
#include "d3d12_pipelines.hpp"
#include "d3d12_quad_types.hpp"
#include "d3d12_text_quad_batch.hpp"
#include "d3d12_image_cache.hpp"
#include "d3d12_text_textures.hpp"
#include "d3d12_command_context.hpp"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <flat_map>
#include <span>
#include <vector>

namespace corehost::d3d12ui
{

// Header-only owner of the top-level window's D3D12 device and composition
// swapchain. The renderer is stored directly in the window host; it is never
// heap allocated.
class d3d12_window_renderer
{
  public:
    d3d12_window_renderer() = default;

    explicit d3d12_window_renderer(HWND window)
    {
        initialize(window);
    }

    ~d3d12_window_renderer()
    {
        reset();
    }

    d3d12_window_renderer(const d3d12_window_renderer &) = delete;
    d3d12_window_renderer &operator=(const d3d12_window_renderer &) = delete;

    device_result initialize(HWND window)
    {
        assert(window != nullptr);
        assert(!initialized_);

        window_ = window;

        RECT client{};
        if (::GetClientRect(window_, &client) == FALSE)
        {
            winrt::throw_last_error();
        }
        width_ = static_cast<UINT>(client.right - client.left);
        height_ = static_cast<UINT>(client.bottom - client.top);

        if (const auto result = create_device(); result != device_result::success)
            return result;
        if (const auto result = create_text_pipeline(); result != device_result::success)
            return result;
        if (const auto result = create_swapchain(); result != device_result::success)
            return result;
        initialized_ = true;
        return device_result::success;
    }

    void reset() noexcept
    {
        initialized_ = false;
        images_.reset();
        text_textures_.reset();
        pipelines_.reset();
        layers_.reset();
        commands_.reset();
        text_batch_.reset();
        device_ = {};
        width_ = 0;
        height_ = 0;
    }

    device_result set_text_texture(std::span<const std::uint8_t> alpha, UINT width, UINT height)
    {
        if (!initialized_)
        {
            return device_result::failed;
        }
        return upload_text_texture(alpha, false, width, height);
    }

    device_result set_color_text_texture(std::span<const std::uint8_t> rgba, UINT width, UINT height)
    {
        if (!initialized_)
        {
            return device_result::failed;
        }
        return upload_text_texture(rgba, true, width, height);
    }

    void set_clear_color(float r, float g, float b, float a) noexcept
    {
        clear_color_[0] = r;
        clear_color_[1] = g;
        clear_color_[2] = b;
        clear_color_[3] = a;
    }

    void set_present_dirty_rect(const RECT &rect) noexcept
    {
        dirty_rect_ = rect;
        has_dirty_rect_ = true;
    }

    void set_text_quads(std::span<const text_quad> quads)
    {
        text_batch_.set_text(quads);
    }

    void set_color_text_quads(std::span<const text_quad> quads)
    {
        text_batch_.set_color(quads);
    }

    void set_image_quads(std::span<const image_quad> quads)
    {
        images_.set_quads(quads);
    }

    device_result set_image_texture(std::uint32_t texture_id, std::span<const std::uint8_t> rgba, UINT width,
                                    UINT height)
    {
        if (!initialized_)
        {
            return device_result::failed;
        }
        return images_.upload(device_.get(), commands_, texture_id, rgba, width, height);
    }

    void remove_image_texture(std::uint32_t texture_id)
    {
        images_.remove(texture_id);
    }

    void set_text_correction(float grayscale_enhanced_contrast, const std::array<float, 4> &gamma_ratios) noexcept
    {
        grayscale_enhanced_contrast_ = grayscale_enhanced_contrast;
        gamma_ratios_ = gamma_ratios;
    }

    device_result resize(UINT width, UINT height)
    {
        if (!initialized_ || width == 0 || height == 0 || (width == width_ && height == height_))
        {
            return device_result::success;
        }

        width_ = width;
        height_ = height;
        if (const auto result = wait_for_gpu(); result != device_result::success)
            return result;
        if (const auto result = layers_.resize(width_, height_); result != device_result::success)
            return result;
        (void)render();
        return device_result::success;
    }

    device_result render()
    {
        if (!initialized_)
        {
            return device_result::success;
        }
        UINT index{};
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        const auto record_result = commands_.record(
            [&](ID3D12GraphicsCommandList *command_list) { return encode_base(command_list, rtv, index); });
        if (record_result != device_result::success)
        {
            return record_result;
        }

        const bool use_dirty_rect = present_dirty_supported_ && has_dirty_rect_ &&
                                    dirty_rect_.left < dirty_rect_.right && dirty_rect_.top < dirty_rect_.bottom;
        const auto present_result = layers_.present(index, use_dirty_rect ? &dirty_rect_ : nullptr);
        if (present_result == device_result::success)
        {
            has_dirty_rect_ = false;
        }
        return present_result;
    }

  private:
    device_result encode_base(ID3D12GraphicsCommandList *command_list, D3D12_CPU_DESCRIPTOR_HANDLE &rtv, UINT &index)
    {
        if (const auto result = layers_.begin_frame(command_list, rtv, index); result != device_result::success)
        {
            return result;
        }
        command_list->ClearRenderTargetView(rtv, clear_color_, 0, nullptr);
        configure_frame(command_list, rtv);
        text_batch_.draw_text(command_list, width_, height_, pipelines_, grayscale_enhanced_contrast_, gamma_ratios_);
        text_batch_.draw_color(command_list, width_, height_, pipelines_, grayscale_enhanced_contrast_, gamma_ratios_);
        images_.draw(command_list, width_, height_, pipelines_, grayscale_enhanced_contrast_, gamma_ratios_);
        layers_.end_frame(command_list, index);
        return device_result::success;
    }

    void configure_frame(ID3D12GraphicsCommandList *command_list, D3D12_CPU_DESCRIPTOR_HANDLE rtv) const
    {
        D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f};
        D3D12_RECT scissor{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
        command_list->RSSetViewports(1, &viewport);
        command_list->RSSetScissorRects(1, &scissor);
        command_list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    }

    device_result upload_text_texture(std::span<const std::uint8_t> pixels, bool color_alpha, UINT width, UINT height)
    {
        if (!initialized_)
        {
            return device_result::failed;
        }
        if (color_alpha)
        {
            return text_textures_.upload_color(device_.get(), commands_, pipelines_, pixels, width, height);
        }
        return text_textures_.upload_text(device_.get(), commands_, pipelines_, pixels, width, height);
    }
    device_result wait_for_gpu()
    {
        return commands_.wait();
    }

    device_result create_device()
    {
        if (const auto result =
                check_result(::D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(device_.put())));
            result != device_result::success)
        {
            return result;
        }
        return commands_.initialize(device_.get());
    }

    device_result create_text_pipeline()
    {
        return pipelines_.initialize(device_.get());
    }

    device_result create_swapchain()
    {
        return layers_.initialize(window_, device_.get(), commands_);
    }

    // GPU resource modules are released in reverse dependency order.
    winrt::com_ptr<ID3D12Device> device_;
    d3d12_command_context commands_;
    d3d12_pipelines pipelines_;
    d3d12_composition_layers layers_;
    d3d12_text_quad_batch text_batch_;
    d3d12_image_cache images_;
    d3d12_text_textures text_textures_;

    // Frame-local presentation state.
    HWND window_{};
    UINT width_{};
    UINT height_{};
    bool initialized_{};
    RECT dirty_rect_{};
    bool has_dirty_rect_{};
    bool present_dirty_supported_{true};
    float clear_color_[4]{0.015f, 0.015f, 0.02f, 1.0f};
    float grayscale_enhanced_contrast_{};
    std::array<float, 4> gamma_ratios_{};
};

} // namespace corehost::d3d12ui

#pragma once

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>
#include "utility/log.hpp"
#include "win32/event.hpp"
#include "d3d12_result.hpp"
#include "d3d12_composition_layers.hpp"
#include "d3d12_pipelines.hpp"
#include "d3d12_quad_types.hpp"
#include "d3d12_text_quad_draw.hpp"
#include "d3d12_image_cache.hpp"
#include "d3d12_image_draw.hpp"
#include "d3d12_texture_upload.hpp"
#include "libinterop/window_geometry.hpp"
#include "d3d12_text_textures.hpp"
#include "d3d12_command_context.hpp"

#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace corehost::d3d12ui
{

// Header-only owner of the top-level window's D3D12 device and composition
// swapchain. The renderer is stored directly in the window host; it is never
// heap allocated.
class d3d12_window_renderer
{
  public:
    static constexpr std::size_t quad_layer_count = 3;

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
        const auto client_width = client.right - client.left;
        const auto client_height = client.bottom - client.top;
        assert(client_width > 0 && client_width <= std::numeric_limits<interop::window_dimension>::max());
        assert(client_height > 0 && client_height <= std::numeric_limits<interop::window_dimension>::max());
        size_ = {static_cast<interop::window_dimension>(client_width),
                 static_cast<interop::window_dimension>(client_height)};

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
        uploader_.reset();
        pipelines_.reset();
        layers_.reset();
        commands_.reset();
        text_quad_layers_.fill({});
        color_quad_layers_.fill({});
        image_quad_layers_.fill({});
        device_ = {};
        size_ = {};
        dirty_rect_ = {};
    }

    device_result set_text_texture(std::span<const std::uint8_t> alpha, interop::texture_extent size)
    {
        if (!initialized_)
        {
            return device_result::failed;
        }
        return upload_text_texture(alpha, false, size);
    }

    device_result set_color_text_texture(std::span<const std::uint8_t> rgba, interop::texture_extent size)
    {
        if (!initialized_)
        {
            return device_result::failed;
        }
        return upload_text_texture(rgba, true, size);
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
    }

    // Borrowed frame spans. The caller keeps the owning quad caches alive until
    // render() returns; each layer is drawn in order within its quad type.
    void set_quad_layers(std::span<const std::span<const text_quad>> text,
                         std::span<const std::span<const text_quad>> color,
                         std::span<const std::span<const image_quad>> image) noexcept
    {
        assert(text.size() <= text_quad_layers_.size());
        assert(color.size() <= color_quad_layers_.size());
        assert(image.size() <= image_quad_layers_.size());
        for (std::size_t index = 0; index < text_quad_layers_.size(); ++index)
        {
            text_quad_layers_[index] = index < text.size() ? text[index] : std::span<const text_quad>{};
            color_quad_layers_[index] = index < color.size() ? color[index] : std::span<const text_quad>{};
            image_quad_layers_[index] = index < image.size() ? image[index] : std::span<const image_quad>{};
        }
    }

    device_result set_image_texture(std::uint32_t texture_id, std::span<const std::uint8_t> rgba,
                                    interop::image_extent size)
    {
        if (!initialized_)
        {
            return device_result::failed;
        }
        return images_.upload(device_.get(), commands_, uploader_, texture_id, rgba, size);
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

    device_result resize(interop::window_extent size)
    {
        if (!initialized_ || size.width <= 0 || size.height <= 0 ||
            (size.width == size_.width && size.height == size_.height))
        {
            return device_result::success;
        }

        if (const auto result = wait_for_gpu(); result != device_result::success)
            return result;
        if (const auto result = layers_.resize(size); result != device_result::success)
            return result;
        size_ = size;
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
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto render_start = std::chrono::steady_clock::now();
#endif
        const auto record_result = commands_.record(
            [&](ID3D12GraphicsCommandList *command_list) { return encode_frame(command_list, rtv, index); });
        if (record_result != device_result::success)
        {
            return record_result;
        }
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto record_end = std::chrono::steady_clock::now();
#endif

        const bool use_dirty_rect = dirty_rect_.left < dirty_rect_.right && dirty_rect_.top < dirty_rect_.bottom;
        const auto present_result = layers_.present(index, use_dirty_rect ? &dirty_rect_ : nullptr);
        if (present_result == device_result::success)
        {
            dirty_rect_ = {};
        }
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto render_end = std::chrono::steady_clock::now();
        const auto duration = [](auto begin, auto end) {
            return std::chrono::duration<float, std::milli>(end - begin).count();
        };
        LOG2("render record=%.3f present=%.3f total=%.3f dirty=%d", duration(render_start, record_end),
             duration(record_end, render_end), duration(render_start, render_end), use_dirty_rect ? 1 : 0);
#endif
        return present_result;
    }

  private:
    device_result encode_frame(ID3D12GraphicsCommandList *command_list, D3D12_CPU_DESCRIPTOR_HANDLE &rtv, UINT &index)
    {
        if (const auto result = layers_.begin_frame(command_list, rtv, index); result != device_result::success)
        {
            return result;
        }
        command_list->ClearRenderTargetView(rtv, clear_color_, 0, nullptr);
        configure_frame(command_list, rtv);
        const auto width = static_cast<UINT>(size_.width);
        const auto height = static_cast<UINT>(size_.height);
        for (const auto layer : text_quad_layers_)
        {
            draw_text_quads(command_list, width, height, pipelines_, layer, grayscale_enhanced_contrast_,
                            gamma_ratios_);
        }
        for (const auto layer : color_quad_layers_)
        {
            draw_color_quads(command_list, width, height, pipelines_, layer, grayscale_enhanced_contrast_,
                             gamma_ratios_);
        }
        for (const auto layer : image_quad_layers_)
        {
            draw_image_quads(command_list, width, height, pipelines_, images_, layer, grayscale_enhanced_contrast_,
                             gamma_ratios_);
        }
        layers_.end_frame(command_list, index);
        return device_result::success;
    }

    void configure_frame(ID3D12GraphicsCommandList *command_list, D3D12_CPU_DESCRIPTOR_HANDLE rtv) const
    {
        const auto width = static_cast<UINT>(size_.width);
        const auto height = static_cast<UINT>(size_.height);
        D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
        D3D12_RECT scissor{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
        command_list->RSSetViewports(1, &viewport);
        command_list->RSSetScissorRects(1, &scissor);
        command_list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    }

    device_result upload_text_texture(std::span<const std::uint8_t> pixels, bool color_alpha,
                                      interop::texture_extent size)
    {
        if (color_alpha)
        {
            return text_textures_.upload_color(device_.get(), commands_, uploader_, pipelines_, pixels, size);
        }
        return text_textures_.upload_text(device_.get(), commands_, uploader_, pipelines_, pixels, size);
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
    d3d12_image_cache images_;
    d3d12_text_textures text_textures_;
    d3d12_texture_uploader uploader_;
    std::array<std::span<const text_quad>, quad_layer_count> text_quad_layers_{};
    std::array<std::span<const text_quad>, quad_layer_count> color_quad_layers_{};
    std::array<std::span<const image_quad>, quad_layer_count> image_quad_layers_{};

    // Frame-local presentation state.
    HWND window_{};
    interop::window_extent size_{};
    bool initialized_{};
    RECT dirty_rect_{};
    float clear_color_[4]{0.015f, 0.015f, 0.02f, 1.0f};
    float grayscale_enhanced_contrast_{};
    std::array<float, 4> gamma_ratios_{};
};

} // namespace corehost::d3d12ui

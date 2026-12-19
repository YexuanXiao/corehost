#pragma once

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>
#include "utility/log.hpp"
#include "win32/event.hpp"
#include "d3d12_result.hpp"
#include "d3d12_device.hpp"
#include "d3d12_descriptor_allocator.hpp"
#include "d3d12_descriptor_heap.hpp"
#include "d3d12_image_atlas.hpp"
#include "d3d12_image_pipeline.hpp"
#include "d3d12_quad_types.hpp"
#include "d3d12_text_atlas.hpp"
#include "d3d12_text_pipeline.hpp"
#include "d3d12_texture_upload.hpp"
#include "d3d12_window_target.hpp"
#include "libinterop/window_geometry.hpp"
#include "libinterop/dpi.hpp"
#include "d3d12_command_queue.hpp"
#include "d3d12_frame_context.hpp"
#include "d3d12_upload_arena.hpp"
#include "d3d12_quad_buffer.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace corehost::d3d12ui
{

template <typename Clock, typename Duration>
[[nodiscard]] float elapsed_milliseconds(std::chrono::time_point<Clock, Duration> begin,
                                         std::chrono::time_point<Clock, Duration> end) noexcept
{
    return std::chrono::duration<float, std::milli>(end - begin).count();
}

// Header-only owner of the top-level window's D3D12 device and composition
// swapchain. The renderer is stored directly in the window host; it is never
// heap allocated.
class d3d12_window_renderer
{
  public:
    static constexpr std::size_t quad_layer_count = 3;
    static constexpr UINT srv_descriptor_capacity = 2048;

    d3d12_window_renderer() = default;

    ~d3d12_window_renderer()
    {
        reset();
    }

    d3d12_window_renderer(const d3d12_window_renderer &) = delete;
    d3d12_window_renderer &operator=(const d3d12_window_renderer &) = delete;

    device_result initialize(HWND window, UINT dpi)
    {
        assert(window != nullptr);
        assert(!initialized_);
        assert(dpi != 0);

        window_ = window;
        dpi_ = dpi;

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
        if (const auto result = queue_.initialize(device_.get()); result != device_result::success)
            return result;
        if (const auto result = frame_.initialize(device_.get(), queue_); result != device_result::success)
            return result;
        if (const auto result = upload_arena_.initialize(device_.get()); result != device_result::success)
            return result;
        if (const auto result = create_pipelines(); result != device_result::success)
            return result;
        if (const auto result = create_swapchain(); result != device_result::success)
            return result;
        initialized_ = true;
        return device_result::success;
    }

    // Forced teardown for device loss and failed initialization. Normal
    // shutdown must call wait_for_gpu_idle() first so the arena buffers are not
    // released while the last submitted frame still reads them.
    void reset() noexcept
    {
        initialized_ = false;
        frame_open_ = false;
        composition_initialized_ = false;
        quad_buffer_.reset();
        images_.reset();
        text_atlas_.reset();
        upload_arena_.reset();
        text_pipeline_.reset();
        image_pipeline_.reset();
        srv_allocator_.reset();
        srv_heap_.reset();
        window_target_.reset();
        frame_.reset();
        queue_.reset();
        text_quad_layers_.fill({});
        color_quad_layers_.fill({});
        image_quad_layers_.fill({});
        device_.reset();
        size_ = {};
    }

    device_result begin_frame()
    {
        if (!initialized_)
        {
            return device_result::failed;
        }
        if (frame_open_)
        {
            return device_result::success;
        }
        if (const auto result = frame_.begin(); result != device_result::success)
        {
            return result;
        }
        upload_arena_.begin_frame();
        frame_open_ = true;
        return device_result::success;
    }

    device_result set_text_texture(std::span<const std::uint8_t> alpha, interop::texture_extent size)
    {
        if (const auto result = begin_frame(); result != device_result::success)
        {
            return result;
        }
        return upload_text_texture(alpha, false, size);
    }

    device_result set_color_text_texture(std::span<const std::uint8_t> rgba, interop::texture_extent size)
    {
        if (const auto result = begin_frame(); result != device_result::success)
        {
            return result;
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
        if (const auto result = begin_frame(); result != device_result::success)
        {
            return result;
        }
        return images_.upload(device_.get(), frame_.recorder(), uploader_, upload_arena_, srv_heap_, srv_allocator_,
                              texture_id, rgba, size);
    }

    void remove_image_texture(std::uint32_t texture_id)
    {
        images_.remove(texture_id, srv_allocator_);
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

        assert(!frame_open_);
        if (const auto result = frame_.wait_previous(); result != device_result::success)
            return result;
        // The renderer is configured for the content window, not the visible
        // client area. The worker recomputes the content extent and calls
        // configure_content() before presenting the next content frame.
        size_ = size;
        return device_result::success;
    }

    device_result render()
    {
        return render_content();
    }

    device_result render_content(std::span<const std::pair<UINT, UINT>> row_bands = {})
    {
        if (!initialized_)
        {
            return device_result::success;
        }
        if (const auto result = begin_frame(); result != device_result::success)
        {
            return result;
        }
        UINT buffer_index{};
        auto &recorder = frame_.recorder();
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto render_start = std::chrono::steady_clock::now();
#endif
        const auto record_result = encode_content(recorder, buffer_index, row_bands);
        if (record_result != device_result::success)
        {
            frame_.abort();
            frame_open_ = false;
            return record_result;
        }
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto record_end = std::chrono::steady_clock::now();
#endif
        if (const auto submit_result = frame_.submit(); submit_result != device_result::success)
        {
            frame_open_ = false;
            return submit_result;
        }
        frame_open_ = false;
        const auto present_result = window_target_.content().present(buffer_index);
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
        const auto render_end = std::chrono::steady_clock::now();
        LOG2("content render record=%.3f present=%.3f total=%.3f", elapsed_milliseconds(render_start, record_end),
             elapsed_milliseconds(record_end, render_end), elapsed_milliseconds(render_start, render_end));
#endif
        return present_result;
    }

    device_result render_overlay(bool track, interop::window_extent extent)
    {
        if (!initialized_)
        {
            return device_result::success;
        }
        if (const auto result = begin_frame(); result != device_result::success)
        {
            return result;
        }
        auto &target = track ? window_target_.track() : window_target_.thumb();
        UINT index{};
        auto &recorder = frame_.recorder();
        auto *command_list = recorder.command_list();
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        if (const auto result = target.begin_frame(command_list, rtv, index); result != device_result::success)
        {
            frame_.abort();
            frame_open_ = false;
            return result;
        }
        const float transparent[4]{0.0f, 0.0f, 0.0f, 0.0f};
        command_list->ClearRenderTargetView(rtv, transparent, 0, nullptr);
        configure_frame(command_list, rtv, static_cast<UINT>(extent.width), static_cast<UINT>(extent.height));
        if (const auto result = quad_buffer_.upload(upload_arena_, text_quad_layers_, static_cast<float>(extent.width),
                                                    static_cast<float>(extent.height));
            result != device_result::success)
        {
            frame_.abort();
            frame_open_ = false;
            return result;
        }
        if (const auto result =
                draw_layers(recorder, static_cast<UINT>(extent.width), static_cast<UINT>(extent.height));
            result != device_result::success)
        {
            frame_.abort();
            frame_open_ = false;
            return result;
        }
        target.end_frame(command_list, index);
        if (const auto submit_result = frame_.submit(); submit_result != device_result::success)
        {
            frame_open_ = false;
            return submit_result;
        }
        frame_open_ = false;
        return target.present(index, nullptr);
    }

    // Healthy shutdown: the upload arena is still referenced by the last
    // submitted frame until the frame fence completes. Lost-device teardown
    // must call reset() directly because the fence may never complete.
    device_result wait_for_gpu_idle()
    {
        assert(initialized_);
        assert(!frame_open_);
        return frame_.wait_previous();
    }

  private:
    device_result encode_content(d3d12_frame_recorder &recorder, UINT &buffer_index,
                                 std::span<const std::pair<UINT, UINT>> row_bands)
    {
        auto *command_list = recorder.command_list();
        auto &surface = window_target_.content();
        surface.begin_content(command_list);
        const auto rtv = surface.rtv();
        const auto width = static_cast<UINT>(size_.width);
        const auto height = static_cast<UINT>(size_.height);
        const D3D12_RECT full_rect{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
        D3D12_RECT copy_rect = full_rect;
        draw_rects_.clear();
        if (draw_rects_.capacity() < row_bands.size())
        {
            draw_rects_.reserve(row_bands.size());
        }
        for (const auto &[begin, end] : row_bands)
        {
            D3D12_RECT rect{0, static_cast<LONG>(std::min<UINT>(begin, height)), static_cast<LONG>(width),
                            static_cast<LONG>(std::min<UINT>(end, height))};
            assert(rect.top < rect.bottom);
            draw_rects_.push_back(rect);
        }
        if (draw_rects_.empty())
        {
            command_list->ClearRenderTargetView(rtv, clear_color_, 0, nullptr);
            configure_frame(command_list, rtv, width, height);
        }
        else
        {
            command_list->ClearRenderTargetView(rtv, clear_color_, static_cast<UINT>(draw_rects_.size()),
                                                draw_rects_.data());
            copy_rect = draw_rects_.size() == 1 ? draw_rects_.front() : full_rect;
        }
        if (const auto result = quad_buffer_.upload(upload_arena_, text_quad_layers_, static_cast<float>(width),
                                                    static_cast<float>(height));
            result != device_result::success)
        {
            return result;
        }
        if (draw_rects_.empty())
        {
            if (const auto result = draw_layers(recorder, width, height); result != device_result::success)
            {
                return result;
            }
        }
        else
        {
            for (const auto &rect : draw_rects_)
            {
                configure_frame(command_list, rtv, width, height, &rect);
                if (const auto result = draw_layers(recorder, width, height); result != device_result::success)
                {
                    return result;
                }
            }
        }
        return surface.end_content(command_list, buffer_index, copy_rect);
    }

    device_result draw_layers(d3d12_frame_recorder &recorder, UINT width, UINT height)
    {
        const auto text_views = quad_buffer_.views();
        UINT glyph_descriptor{};
        const bool has_glyph_descriptor = text_atlas_.glyph_descriptor(glyph_descriptor);
        for (std::size_t layer_index = 0; layer_index < text_quad_layers_.size(); ++layer_index)
        {
            const auto count = static_cast<UINT>(text_quad_layers_[layer_index].size());
            if (count == 0)
            {
                continue;
            }
            assert(layer_index < text_views.size());
            if (!has_glyph_descriptor)
            {
                return device_result::failed;
            }
            text_pipeline_.draw(recorder, srv_heap_, glyph_descriptor, text_views[layer_index], count,
                                grayscale_enhanced_contrast_, gamma_ratios_);
        }
        UINT color_descriptor{};
        const bool has_color_descriptor = text_atlas_.color_descriptor(color_descriptor);
        for (const auto layer : color_quad_layers_)
        {
            if (layer.empty())
            {
                continue;
            }
            if (!has_color_descriptor)
            {
                return device_result::failed;
            }
            image_pipeline_.draw_color(recorder, srv_heap_, color_descriptor, layer, width, height,
                                       grayscale_enhanced_contrast_, gamma_ratios_);
        }
        for (const auto layer : image_quad_layers_)
        {
            image_pipeline_.draw_images(recorder, srv_heap_, images_, layer, width, height,
                                        grayscale_enhanced_contrast_, gamma_ratios_);
        }
        return device_result::success;
    }

    void configure_frame(ID3D12GraphicsCommandList *command_list, D3D12_CPU_DESCRIPTOR_HANDLE rtv, UINT width,
                         UINT height, const D3D12_RECT *scissor = nullptr) const
    {
        D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
        D3D12_RECT full_scissor{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
        command_list->RSSetViewports(1, &viewport);
        command_list->RSSetScissorRects(1, scissor != nullptr ? scissor : &full_scissor);
        command_list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    }

    device_result upload_text_texture(std::span<const std::uint8_t> pixels, bool color_alpha,
                                      interop::texture_extent size)
    {
        if (color_alpha)
        {
            return text_atlas_.upload_color(device_.get(), frame_.recorder(), uploader_, upload_arena_, srv_heap_,
                                            pixels, size);
        }
        return text_atlas_.upload_text(device_.get(), frame_.recorder(), uploader_, upload_arena_, srv_heap_, pixels,
                                       size);
    }
    device_result create_device()
    {
        return device_.initialize();
    }

    device_result create_pipelines()
    {
        if (const auto result = srv_heap_.initialize(device_.get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
                                                     srv_descriptor_capacity, true);
            result != device_result::success)
        {
            return result;
        }
        srv_allocator_.initialize(srv_heap_);
        if (const auto result = text_atlas_.reserve_descriptors(srv_allocator_); result != device_result::success)
        {
            return result;
        }
        if (const auto result = text_pipeline_.initialize(device_.get()); result != device_result::success)
        {
            return result;
        }
        return image_pipeline_.initialize(device_.get());
    }

    device_result create_swapchain()
    {
        const auto bar_width =
            static_cast<unsigned>(std::max(1.0, std::round(16.0 * corehost::interop::dpi_scale(dpi_))));
        return window_target_.initialize(window_, device_.get(), queue_, size_, size_, bar_width);
    }

  public:
    device_result configure_content(interop::window_extent client, interop::window_extent content, unsigned bar_width)
    {
        if (!initialized_ || frame_open_)
        {
            return device_result::failed;
        }
        if (const auto result = frame_.wait_previous(); result != device_result::success)
        {
            return result;
        }
        const auto result = window_target_.begin_configure(client, content, bar_width);
        if (result == device_result::success)
        {
            size_ = content;
            composition_initialized_ = false;
        }
        return result;
    }

    void update_composition(const content_view_state &view, float thumb_y, bool scrollbar_visible) noexcept
    {
        if (window_target_.pending_configure())
        {
            window_target_.adopt_configure();
            composition_initialized_ = false;
        }
        if (composition_initialized_ && composition_view_ == view && composition_thumb_y_ == thumb_y &&
            composition_scrollbar_visible_ == scrollbar_visible)
        {
            return;
        }
        auto &composition = window_target_.composition();
        composition.set_content_view(view);
        composition.set_scrollbar_visible(scrollbar_visible);
        composition.set_thumb_y(thumb_y);
        composition.commit();
        window_target_.finish_configure();
        composition_view_ = view;
        composition_thumb_y_ = thumb_y;
        composition_scrollbar_visible_ = scrollbar_visible;
        composition_initialized_ = true;
    }

  private:
    // GPU resource modules are released in reverse dependency order.
    d3d12_device device_;
    d3d12_command_queue queue_;
    d3d12_frame_context frame_;
    d3d12_upload_arena upload_arena_;
    d3d12_descriptor_heap srv_heap_;
    d3d12_descriptor_allocator srv_allocator_;
    d3d12_text_pipeline text_pipeline_;
    d3d12_image_pipeline image_pipeline_;
    d3d12_window_target window_target_;
    d3d12_image_atlas images_;
    d3d12_text_atlas text_atlas_;
    d3d12_texture_uploader uploader_;
    d3d12_quad_buffer quad_buffer_;
    std::array<std::span<const text_quad>, quad_layer_count> text_quad_layers_{};
    std::array<std::span<const text_quad>, quad_layer_count> color_quad_layers_{};
    std::array<std::span<const image_quad>, quad_layer_count> image_quad_layers_{};

    // Frame-local presentation state.
    HWND window_{};
    UINT dpi_{};
    interop::window_extent size_{};
    bool initialized_{};
    bool frame_open_{};
    bool composition_initialized_{};
    content_view_state composition_view_{};
    float composition_thumb_y_{};
    bool composition_scrollbar_visible_{};
    std::vector<D3D12_RECT> draw_rects_;
    float clear_color_[4]{0.015f, 0.015f, 0.02f, 1.0f};
    float grayscale_enhanced_contrast_{};
    std::array<float, 4> gamma_ratios_{};
};

} // namespace corehost::d3d12ui

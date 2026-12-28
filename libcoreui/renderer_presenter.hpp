#pragma once

#include "libconfig/config.hpp"
#include "console_theme.hpp"
#include "libd3d12ui/d3d12_window_renderer.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "libuitext/text_engine.hpp"
#include "libinterop/window_geometry.hpp"
#include "utility/log.hpp"
#include "win32/event.hpp"
#include "common/win32/wait.hpp"

#include <Windows.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace corehost::window
{
// Owns the D3D window renderer and the presentation policy around it. The
// worker requests frames through this class instead of touching the renderer
// or device-recovery routines directly.
class renderer_presenter
{
  public:
    enum class recovery_result
    {
        success,
        failed,
        suspended,
    };

    renderer_presenter() = default;
    renderer_presenter(const renderer_presenter &) = delete;
    renderer_presenter &operator=(const renderer_presenter &) = delete;

    d3d12ui::device_result initialize(HWND window, UINT dpi, interop::window_extent client_extent,
                                      uitext::text_engine &text, const config::console_palette &palette,
                                      bool transparent, const config::corehost_config &config)
    {
        const auto result = renderer_.initialize(window, dpi, client_extent, config);
        if (result != d3d12ui::device_result::success)
        {
            return result;
        }
        apply_text_correction(text);
        apply_clear_color(palette, transparent);
        return result;
    }

    [[nodiscard]] bool initialized() const noexcept
    {
        return renderer_.initialized();
    }

    void set_transparent(bool transparent, const config::console_palette &palette) noexcept
    {
        apply_clear_color(palette, transparent);
    }

    // 明暗配色切换时更新清屏色；transparent 状态会一并生效。
    void set_palette(const config::console_palette &palette, bool transparent) noexcept
    {
        apply_clear_color(palette, transparent);
    }

    d3d12ui::device_result configure_content(interop::window_extent client, interop::window_extent content,
                                             unsigned bar_width)
    {
        return renderer_.configure_content(client, content, bar_width);
    }

    void update_client_extent(interop::window_extent client) noexcept
    {
        renderer_.update_client_extent(client);
    }

    void update_composition(const d3d12ui::content_view_state &view, interop::render thumb_y,
                            bool scrollbar_visible) noexcept
    {
        renderer_.update_composition(view, thumb_y, scrollbar_visible);
    }

    d3d12ui::device_result render_overlay(bool track, interop::window_extent extent)
    {
        return renderer_.render_overlay(track, extent);
    }

    [[nodiscard]] bool upload_image(std::uint32_t image_id, std::span<const std::uint8_t> rgba,
                                    interop::image_extent size)
    {
        return renderer_.set_image_texture(image_id, rgba, size) == d3d12ui::device_result::success;
    }

    d3d12ui::device_result present_content(renderer_glyph_cache &glyphs, const renderer_quad_cache &content,
                                           const renderer_quad_cache &cursor, std::span<const D3D12_RECT> row_bands,
                                           interop::window_extent content_extent)
    {
        if (const auto result = renderer_.begin_frame(); result != d3d12ui::device_result::success)
        {
            return result;
        }
        static const renderer_quad_cache empty;
        if (const auto result = submit_atlas(glyphs, content, empty, cursor); result != d3d12ui::device_result::success)
        {
            return result;
        }
        return renderer_.render_content(row_bands, content_extent);
    }

    d3d12ui::device_result present_overlay(bool track, renderer_glyph_cache &glyphs, const renderer_quad_cache &sprite,
                                           interop::window_extent extent)
    {
        if (const auto result = renderer_.begin_frame(); result != d3d12ui::device_result::success)
        {
            return result;
        }
        static const renderer_quad_cache empty;
        if (const auto result = submit_atlas(glyphs, empty, sprite, empty); result != d3d12ui::device_result::success)
        {
            return result;
        }
        return renderer_.render_overlay(track, extent);
    }

    [[nodiscard]] recovery_result recover_device(HWND window, UINT dpi, interop::window_extent client_extent,
                                                 uitext::text_engine &text, renderer_glyph_cache &glyphs,
                                                 const config::console_palette &palette, bool transparent,
                                                 const config::corehost_config &config, win32::event_view stop_event,
                                                 win32::event_view wake_event, const std::atomic_bool &window_minimized)
    {
        static constexpr std::array<DWORD, 4> retry_delays{0, 500, 2000, 8000};
        for (const auto delay : retry_delays)
        {
            if (window_minimized.load(std::memory_order_acquire))
            {
                return suspend_recovery();
            }
            if (delay != 0)
            {
                const auto deadline = ::GetTickCount64() + delay;
                for (;;)
                {
                    if (window_minimized.load(std::memory_order_acquire))
                    {
                        return suspend_recovery();
                    }
                    const auto now = ::GetTickCount64();
                    if (now >= deadline)
                    {
                        break;
                    }
                    const auto wait = win32::wait_any(stop_event, wake_event, static_cast<DWORD>(deadline - now));
                    if (wait.abandoned() || (wait.signaled() && wait.index == 0))
                    {
                        return recovery_result::failed;
                    }
                }
            }

            LOG2("device lost recovery attempt delay=%u", static_cast<unsigned>(delay));
            renderer_.reset();
            const auto init_result = initialize(window, dpi, client_extent, text, palette, transparent, config);
            if (init_result != d3d12ui::device_result::success)
            {
                LOG2("device lost recovery failed delay=%u result=%u", static_cast<unsigned>(delay),
                     static_cast<unsigned>(init_result));
                continue;
            }
            if (window_minimized.load(std::memory_order_acquire))
            {
                return suspend_recovery();
            }
            glyphs.reset();
            glyphs.mark_dirty();
            full_redraw_ = true;
            LOG2("device lost recovery succeeded delay=%u", static_cast<unsigned>(delay));
            return recovery_result::success;
        }
        return recovery_result::failed;
    }

    [[nodiscard]] bool take_full_redraw() noexcept
    {
        const bool value = full_redraw_;
        full_redraw_ = false;
        return value;
    }

    void reset() noexcept
    {
        renderer_.reset();
    }

    // Healthy shutdown must wait for the last submitted frame before reset()
    // releases the upload arena. Device recovery and failed initialization use
    // reset() directly because the completion fence may no longer be usable.
    d3d12ui::device_result shutdown() noexcept
    {
        const auto result = renderer_.wait_for_gpu_idle();
        renderer_.reset();
        return result;
    }

  private:
    [[nodiscard]] recovery_result suspend_recovery() noexcept
    {
        renderer_.reset();
        return recovery_result::suspended;
    }

    void apply_text_correction(uitext::text_engine &text)
    {
        renderer_.set_text_correction(text.grayscale_enhanced_contrast(), text.gamma_ratios());
    }

    d3d12ui::device_result submit_atlas(renderer_glyph_cache &glyphs, const renderer_quad_cache &content,
                                        const renderer_quad_cache &scrollbar, const renderer_quad_cache &cursor)
    {
        if (glyphs.atlas_dirty())
        {
            if (const auto result = renderer_.set_text_texture(
                    glyphs.atlas_pixels(), interop::texture_extent{glyphs.atlas_size(), glyphs.atlas_size()});
                result != d3d12ui::device_result::success)
            {
                return result;
            }
            glyphs.clear_atlas_dirty();
        }

        constexpr auto layer_count = d3d12ui::d3d12_window_renderer::quad_layer_count;
        const std::array<std::span<const renderer_quad_cache::text_quad>, layer_count> text_layers{
            content.text_quads(), scrollbar.text_quads(), cursor.text_quads()};
        const std::array<std::span<const renderer_quad_cache::text_quad>, layer_count> color_layers{
            content.color_quads(), scrollbar.color_quads(), cursor.color_quads()};
        const std::array<std::span<const d3d12ui::image_quad>, layer_count> image_layers{
            content.image_quads(), scrollbar.image_quads(), cursor.image_quads()};
        renderer_.set_quad_layers(text_layers, color_layers, image_layers);

        if (glyphs.color_atlas_dirty())
        {
            if (const auto result = renderer_.set_color_text_texture(
                    glyphs.color_atlas_pixels(),
                    interop::texture_extent{glyphs.color_atlas_size(), glyphs.color_atlas_size()});
                result != d3d12ui::device_result::success)
            {
                return result;
            }
            glyphs.clear_color_atlas_dirty();
        }

        glyphs.prune_images(renderer_);
        LOG2("image cache textures=%u quads=%u", static_cast<unsigned>(glyphs.image_count()),
             static_cast<unsigned>(content.text_quads().size()));
        return d3d12ui::device_result::success;
    }

    void apply_clear_color(const config::console_palette &palette, bool transparent)
    {
        const auto &clear = palette.default_background;
        const auto alpha = transparent ? 0.0f : 1.0f;
        renderer_.set_clear_color(static_cast<interop::render>(clear.r) / 255.0f * alpha,
                                  static_cast<interop::render>(clear.g) / 255.0f * alpha,
                                  static_cast<interop::render>(clear.b) / 255.0f * alpha, alpha);
    }

    d3d12ui::d3d12_window_renderer renderer_;
    bool full_redraw_{};
};
} // namespace corehost::window

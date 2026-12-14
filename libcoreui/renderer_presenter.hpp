#pragma once

#include "libconfig/config.hpp"
#include "console_theme.hpp"
#include "libd3d12ui/d3d12_window_renderer.hpp"
#include "renderer_atlas_submit.hpp"
#include "renderer_device_recovery.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "libuitext/text_engine.hpp"
#include "libinterop/window_geometry.hpp"
#include "win32/event.hpp"

#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace corehost::window
{
// Owns the D3D window renderer and the presentation policy around it. The
// worker requests frames through this class instead of touching the renderer
// or device-recovery routines directly.
class renderer_presenter
{
  public:
    renderer_presenter() = default;
    renderer_presenter(const renderer_presenter &) = delete;
    renderer_presenter &operator=(const renderer_presenter &) = delete;

    d3d12ui::device_result initialize(HWND window, uitext::text_engine &text, const config::font_config &font,
                                      const config::console_palette &palette)
    {
        const auto result = renderer_.initialize(window);
        if (result != d3d12ui::device_result::success)
        {
            return result;
        }
        renderer_device_recovery::apply_text_correction(renderer_, text, font);
        palette_ = palette;
        apply_clear_color(palette);
        return renderer_.render();
    }

    void set_transparent(bool transparent) noexcept
    {
        if (transparent_ == transparent)
        {
            return;
        }

        transparent_ = transparent;
        apply_clear_color(palette_);
    }

    // 明暗配色切换时更新清屏色；transparent_ 状态会一并生效。
    void set_palette(const config::console_palette &palette) noexcept
    {
        palette_ = palette;
        apply_clear_color(palette_);
    }

    d3d12ui::device_result resize(interop::window_extent size)
    {
        return renderer_.resize(size);
    }

    [[nodiscard]] bool upload_image(std::uint32_t image_id, std::span<const std::uint8_t> rgba,
                                    interop::image_extent size)
    {
        return renderer_.set_image_texture(image_id, rgba, size) == d3d12ui::device_result::success;
    }

    d3d12ui::device_result present_base(renderer_glyph_cache &glyphs, const renderer_quad_cache &content,
                                        const renderer_quad_cache &scrollbar, const renderer_quad_cache &cursor,
                                        const std::optional<RECT> &dirty)
    {
        if (dirty)
        {
            renderer_.set_present_dirty_rect(*dirty);
        }
        if (const auto result = renderer_.begin_frame(); result != d3d12ui::device_result::success)
        {
            return result;
        }
        if (const auto result = renderer_atlas_submit::submit(renderer_, glyphs, content, scrollbar, cursor);
            result != d3d12ui::device_result::success)
        {
            return result;
        }
        return renderer_.render();
    }

    [[nodiscard]] bool recover_device(HWND window, uitext::text_engine &text, renderer_glyph_cache &glyphs,
                                      const config::font_config &font, const config::console_palette &palette,
                                      win32::event_view stop_event)
    {
        return renderer_device_recovery::recover_renderer(renderer_, window, text, glyphs, font, palette, transparent_,
                                                          full_redraw_, stop_event);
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
    void apply_clear_color(const config::console_palette &palette)
    {
        const auto &clear = palette.default_background;
        const auto alpha = transparent_ ? 0.0f : 1.0f;
        renderer_.set_clear_color(static_cast<interop::render>(clear.r) / 255.0f * alpha,
                                  static_cast<interop::render>(clear.g) / 255.0f * alpha,
                                  static_cast<interop::render>(clear.b) / 255.0f * alpha, alpha);
    }

    d3d12ui::d3d12_window_renderer renderer_;
    config::console_palette palette_{};
    bool transparent_{};
    bool full_redraw_{};
};
} // namespace corehost::window

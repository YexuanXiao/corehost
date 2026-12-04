#pragma once

#include "config.hpp"
#include "console_theme.hpp"
#include "d3d12_window_renderer.hpp"
#include "renderer_atlas_submit.hpp"
#include "renderer_device_recovery.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "text_engine.hpp"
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
        apply_clear_color(palette);
        (void)renderer_.render();
        return d3d12ui::device_result::success;
    }

    void set_transparent(bool transparent) noexcept
    {
        transparent_ = transparent;
    }

    void resize(UINT width, UINT height)
    {
        renderer_.resize(width, height);
    }

    [[nodiscard]] bool upload_image(std::uint32_t image_id, std::span<const std::uint8_t> rgba, std::uint32_t width,
                                    std::uint32_t height)
    {
        return renderer_.set_image_texture(image_id, rgba, width, height) == d3d12ui::device_result::success;
    }

    d3d12ui::device_result present_base(renderer_glyph_cache &glyphs, renderer_quad_cache &quads,
                                        const std::optional<RECT> &dirty)
    {
        if (dirty)
        {
            renderer_.set_present_dirty_rect(*dirty);
        }
        renderer_atlas_submit::submit(renderer_, glyphs, quads);
        return renderer_.render();
    }

    [[nodiscard]] bool recover_device(HWND window, uitext::text_engine &text, renderer_glyph_cache &glyphs,
                                      const config::font_config &font, const config::console_palette &palette,
                                      win32::event &stop_event)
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

  private:
    void apply_clear_color(const config::console_palette &palette)
    {
        const auto &clear = palette.default_background;
        renderer_.set_clear_color(static_cast<float>(clear.r) / 255.0f, static_cast<float>(clear.g) / 255.0f,
                                  static_cast<float>(clear.b) / 255.0f, transparent_ ? 0.0f : 1.0f);
    }

    d3d12ui::d3d12_window_renderer renderer_;
    bool transparent_{};
    bool full_redraw_{};
};
} // namespace corehost::window

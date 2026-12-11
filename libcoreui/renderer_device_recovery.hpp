#pragma once

#include "libconfig/config.hpp"
#include "libd3d12ui/d3d12_window_renderer.hpp"
#include "libuitext/text_engine.hpp"
#include "renderer_glyph_cache.hpp"
#include "win32/event.hpp"
#include "utility/log.hpp"

#include <winrt/base.h>

#include <array>
#include <Windows.h>

namespace corehost::window::renderer_device_recovery
{
inline void apply_text_correction(d3d12ui::d3d12_window_renderer &renderer, uitext::text_engine &text,
                                  const config::font_config &font)
{
    interop::render contrast = 0.0f;
    std::array<interop::render, 4> gamma_ratios{};
    if (font_turning_contrast(font.turning))
    {
        contrast = text.grayscale_enhanced_contrast();
    }
    if (font_turning_gamma(font.turning))
    {
        gamma_ratios = text.gamma_ratios();
    }
    renderer.set_text_correction(contrast, gamma_ratios);
}

inline bool is_device_lost_result(HRESULT result) noexcept
{
    return result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET ||
           result == DXGI_ERROR_DEVICE_HUNG || result == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

inline bool is_device_lost_error(const winrt::hresult_error &error) noexcept
{
    return is_device_lost_result(static_cast<HRESULT>(error.code()));
}

inline bool recover_renderer(d3d12ui::d3d12_window_renderer &renderer, HWND window, uitext::text_engine &text,
                             renderer_glyph_cache &glyphs, const config::font_config &font,
                             const config::console_palette &palette, bool transparent, bool &force_full,
                             win32::event_view stop_event)
{
    static constexpr std::array<DWORD, 4> retry_delays{0, 500, 2000, 8000};
    for (const auto delay : retry_delays)
    {
        if (delay != 0)
        {
            const auto wait = win32::wait_one(stop_event, delay);
            if (wait.signaled() || wait.abandoned())
            {
                return false;
            }
        }

        LOG2("device lost recovery attempt delay=%u", static_cast<unsigned>(delay));
        renderer.reset();
        const auto init_result = renderer.initialize(window);
        if (init_result != d3d12ui::device_result::success)
        {
            LOG2("device lost recovery failed delay=%u result=%u", static_cast<unsigned>(delay),
                 static_cast<unsigned>(init_result));
            continue;
        }
        apply_text_correction(renderer, text, font);
        const auto &clear = palette.default_background;
        renderer.set_clear_color(static_cast<interop::render>(clear.r) / 255.0f,
                                 static_cast<interop::render>(clear.g) / 255.0f,
                                 static_cast<interop::render>(clear.b) / 255.0f, transparent ? 0.0f : 1.0f);
        glyphs.reset();
        glyphs.mark_dirty();
        force_full = true;
        LOG2("device lost recovery succeeded delay=%u", static_cast<unsigned>(delay));
        return true;
    }
    return false;
}
} // namespace corehost::window::renderer_device_recovery

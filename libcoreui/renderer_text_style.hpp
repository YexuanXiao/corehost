#pragma once

#include "console_theme.hpp"
#include "libconfig/config.hpp"
#include "libinterop/render_geometry.hpp"
#include "libscreen/cell.hpp"
#include "libscreen/whitespace.hpp"
#include "libuitext/box_drawing_glyphs.hpp"
#include "libuitext/safe_glyph_cache.hpp"
#include "libuitext/text_engine.hpp"
#include "renderer_quad_utils.hpp"

#include <cassert>
#include <cstdint>
#include <vector>

namespace corehost::window
{
[[nodiscard]] inline bool text_style_bold(const screen::text_style &style) noexcept
{
    return quad_utils::has_attribute(style, screen::text_style_attribute::bold);
}

[[nodiscard]] inline bool text_style_italic(const screen::text_style &style) noexcept
{
    return quad_utils::has_attribute(style, screen::text_style_attribute::italic);
}

[[nodiscard]] inline uitext::font_style text_style_font_style(const screen::text_style &style) noexcept
{
    return static_cast<uitext::font_style>((text_style_bold(style) ? 1u : 0u) | (text_style_italic(style) ? 2u : 0u));
}

[[nodiscard]] inline bool text_style_blink_off(const config::corehost_config &config, const screen::text_style &style,
                                               bool text_blink_on) noexcept
{
    return config.text.blink_enable && quad_utils::has_attribute(style, screen::text_style_attribute::blink) &&
           !text_blink_on;
}

// DECSCNM toggles the effective reverse-video bit for every cell without
// modifying the underlying screen data. SGR 7 remains a per-cell bit.
[[nodiscard]] inline screen::text_style renderer_style(const screen::text_style &style, bool screen_reversed) noexcept
{
    if (!screen_reversed)
    {
        return style;
    }
    auto effective = style;
    effective.attributes ^= screen::text_style_attribute_bit(screen::text_style_attribute::negative);
    return effective;
}

[[nodiscard]] inline interop::render text_style_alpha(const config::corehost_config &config,
                                                      const config::color_scheme &scheme,
                                                      const screen::text_style &style) noexcept
{
    return quad_utils::has_attribute(style, screen::text_style_attribute::faint) &&
                   scheme.palette.faint == config::faint_mode::alpha
               ? 0.5f
               : 1.0f;
}

[[nodiscard]] inline bool is_complex_cell(const screen::cell &value) noexcept
{
    if (value.is_blank() || value.is_continuation())
    {
        return false;
    }
    if (value.has_cluster())
    {
        return true;
    }
    const auto primary = value.primary();
    if (uitext::is_ascii_printable(primary))
    {
        return false;
    }
    return !is_white_space(primary) && !uitext::box_drawing::contains(primary) &&
           !uitext::is_safe_glyph_cache_key(primary);
}

[[nodiscard]] inline config::console_color cell_foreground(const config::corehost_config &config,
                                                           const config::color_scheme &scheme,
                                                           const screen::text_style &style) noexcept
{
    auto foreground = foreground_color(style, scheme.palette, config.text.bold_is_bright);
    if (quad_utils::has_attribute(style, screen::text_style_attribute::faint) &&
        scheme.palette.faint == config::faint_mode::blend_background)
    {
        foreground = blend_color(foreground, background_color(style, scheme.palette), 0.5f);
    }
    return foreground;
}

[[nodiscard]] inline std::uint32_t packed_color(config::console_color value) noexcept
{
    return (static_cast<std::uint32_t>(value.r) << 16) | (static_cast<std::uint32_t>(value.g) << 8) |
           static_cast<std::uint32_t>(value.b);
}

inline void append_color_span(std::vector<uitext::text_color_span> &spans, interop::text_offset offset,
                              interop::text_length length, config::console_color value)
{
    assert(length != 0);
    const auto packed = packed_color(value);
    if (!spans.empty())
    {
        auto &back = spans.back();
        if (back.color == packed && back.offset + back.length == offset)
        {
            back.length += static_cast<std::uint32_t>(length);
            return;
        }
    }
    spans.push_back(
        {.offset = static_cast<std::uint32_t>(offset), .length = static_cast<std::uint32_t>(length), .color = packed});
}
} // namespace corehost::window

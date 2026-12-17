#pragma once

#include "libconfig/color_types.hpp"
#include "libconfig/config.hpp"
#include "libinterop/render_geometry.hpp"
#include "libscreen/style.hpp"

#include <array>
#include <cstdint>

namespace corehost::window
{

[[nodiscard]] inline const config::color_scheme &select_color_scheme(const config::corehost_config &config,
                                                                     bool dark) noexcept
{
    const auto &color = config.color;
    return (color.mode == config::theme_mode::light || (color.mode == config::theme_mode::auto_mode && !dark))
               ? color.light
               : color.dark;
}

[[nodiscard]] inline config::console_color resolve_color(const screen::color &value,
                                                         const config::console_palette &palette,
                                                         bool foreground) noexcept
{
    switch (value.kind)
    {
    case screen::color_kind::default_color:
        return foreground ? palette.default_foreground : palette.default_background;
    case screen::color_kind::indexed: {
        const auto index = value.value & 0xFFu;
        if (index < 16)
        {
            return palette.indexed[index];
        }
        if (index < 232)
        {
            const auto cube = index - 16;
            constexpr std::uint8_t levels[6] = {0, 95, 135, 175, 215, 255};
            return config::console_color{levels[(cube / 36) % 6], levels[(cube / 6) % 6], levels[cube % 6]};
        }
        if (index < 256)
        {
            const auto level = static_cast<std::uint8_t>(8 + 10 * (index - 232));
            return config::console_color{level, level, level};
        }
        return foreground ? palette.default_foreground : palette.default_background;
    }
    case screen::color_kind::rgb:
        return config::console_color{static_cast<std::uint8_t>((value.value >> 16) & 0xFF),
                                     static_cast<std::uint8_t>((value.value >> 8) & 0xFF),
                                     static_cast<std::uint8_t>(value.value & 0xFF)};
    }
    return foreground ? palette.default_foreground : palette.default_background;
}

[[nodiscard]] inline config::console_color foreground_color(const screen::text_style &style,
                                                            const config::console_palette &palette,
                                                            bool bold_is_bright = false) noexcept
{
    auto effective = style;
    if (bold_is_bright &&
        (effective.attributes & screen::text_style_attribute_bit(screen::text_style_attribute::bold)) != 0 &&
        effective.foreground.kind == screen::color_kind::indexed && effective.foreground.value < 8)
    {
        effective.foreground.value += 8;
    }
    const bool negative =
        (effective.attributes & screen::text_style_attribute_bit(screen::text_style_attribute::negative)) != 0;
    return negative ? resolve_color(effective.background, palette, false)
                    : resolve_color(effective.foreground, palette, true);
}

[[nodiscard]] inline std::uint8_t blend_channel(std::uint8_t foreground, std::uint8_t background,
                                                interop::render amount) noexcept
{
    return static_cast<std::uint8_t>(static_cast<interop::render>(foreground) * (1.0f - amount) +
                                     static_cast<interop::render>(background) * amount);
}

[[nodiscard]] inline config::console_color blend_color(config::console_color foreground,
                                                       config::console_color background,
                                                       interop::render amount) noexcept
{
    return config::console_color{blend_channel(foreground.r, background.r, amount),
                                 blend_channel(foreground.g, background.g, amount),
                                 blend_channel(foreground.b, background.b, amount)};
}

// 输入法 composition 的底色：只把少量前景混进背景，才能和默认前景保持高对比。
[[nodiscard]] inline config::console_color composition_highlight_color(const config::console_palette &palette) noexcept
{
    return blend_color(palette.default_foreground, palette.default_background, 0.85f);
}

[[nodiscard]] inline config::console_color background_color(const screen::text_style &style,
                                                            const config::console_palette &palette) noexcept
{
    const bool negative =
        (style.attributes & screen::text_style_attribute_bit(screen::text_style_attribute::negative)) != 0;
    return negative ? resolve_color(style.foreground, palette, true) : resolve_color(style.background, palette, false);
}

} // namespace corehost::window

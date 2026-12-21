#pragma once

#include "libconfig/config.hpp"

#include <array>
#include <cstdint>

namespace corehost::console
{

// Terminal-owned color state. UI colors such as selection, underline,
// hyperlink, and scrollbar remain in config::color_scheme.
struct terminal_colors
{
    std::array<std::uint32_t, 16> indexed{};
    std::uint32_t foreground{};
    std::uint32_t background{};
    std::uint32_t cursor{};

    friend constexpr bool operator==(const terminal_colors &, const terminal_colors &) noexcept = default;
};

[[nodiscard]] constexpr std::uint32_t rgb_value(const config::console_color &color) noexcept
{
    return (static_cast<std::uint32_t>(color.r) << 16) | (static_cast<std::uint32_t>(color.g) << 8) |
           static_cast<std::uint32_t>(color.b);
}

[[nodiscard]] constexpr config::console_color console_color_from_rgb(std::uint32_t value) noexcept
{
    return config::console_color{static_cast<std::uint8_t>((value >> 16) & 0xFFu),
                                 static_cast<std::uint8_t>((value >> 8) & 0xFFu),
                                 static_cast<std::uint8_t>(value & 0xFFu)};
}

[[nodiscard]] inline terminal_colors default_terminal_colors() noexcept
{
    const auto palette = config::console_palette::campbell();
    terminal_colors result{};
    for (std::size_t index = 0; index < result.indexed.size(); ++index)
    {
        result.indexed[index] = rgb_value(palette.indexed[index]);
    }
    result.foreground = rgb_value(palette.default_foreground);
    result.background = rgb_value(palette.default_background);
    result.cursor = result.foreground;
    return result;
}

[[nodiscard]] inline terminal_colors terminal_colors_from_scheme(const config::color_scheme &scheme) noexcept
{
    terminal_colors result{};
    for (std::size_t index = 0; index < result.indexed.size(); ++index)
    {
        result.indexed[index] = rgb_value(scheme.palette.indexed[index]);
    }
    result.foreground = rgb_value(scheme.palette.default_foreground);
    result.background = rgb_value(scheme.palette.default_background);
    result.cursor = rgb_value(scheme.cursor);
    return result;
}

} // namespace corehost::console

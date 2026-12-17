#pragma once

#include <cstdint>

namespace corehost::uitext
{

enum class font_style : std::uint8_t
{
    regular = 0,
    bold = 1,
    italic = 2,
    bold_italic = 3,
};

[[nodiscard]] constexpr bool font_style_bold(font_style style) noexcept
{
    return (static_cast<std::uint8_t>(style) & 1u) != 0;
}

[[nodiscard]] constexpr bool font_style_italic(font_style style) noexcept
{
    return (static_cast<std::uint8_t>(style) & 2u) != 0;
}

} // namespace corehost::uitext

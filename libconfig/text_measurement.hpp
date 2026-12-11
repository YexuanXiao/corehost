#pragma once

#include <cstdint>

namespace corehost::config
{
enum class text_measurement : std::uint8_t
{
    console = 0,
    graphemes,
    wcswidth,
};

inline constexpr text_measurement default_text_measurement = text_measurement::graphemes;
} // namespace corehost::config
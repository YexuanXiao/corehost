#pragma once

#include "text_measurement.hpp"

#include <cstddef>
#include <cstdint>

namespace corehost::config
{
inline constexpr std::uint32_t default_start_acp = 65001;
inline constexpr std::uint32_t default_initial_columns = 120;
inline constexpr std::uint32_t default_initial_rows = 30;
inline constexpr std::uint32_t default_min_columns = 35;
inline constexpr std::uint32_t default_min_rows = 2;
inline constexpr bool default_ambiguous_is_wide = false;

struct console_config
{
    text_measurement text_measurement{default_text_measurement};
    bool ambiguous_is_wide{default_ambiguous_is_wide};
    std::uint32_t start_acp{default_start_acp};
    std::uint32_t initial_cols{default_initial_columns};
    std::uint32_t initial_rows{default_initial_rows};
};
} // namespace corehost::config
#pragma once

#include "libconfig/config.hpp"

namespace corehost::renderer_config
{
inline const config::color_scheme &select_scheme(const config::color_config &color, bool dark) noexcept
{
    return (color.mode == config::theme_mode::light || (color.mode == config::theme_mode::auto_mode && !dark))
               ? color.light
               : color.dark;
}
} // namespace corehost::renderer_config

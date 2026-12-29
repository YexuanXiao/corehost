#pragma once

#include "libconfig/language.hpp"

namespace corehost::localization
{

[[nodiscard]] config::language current_language() noexcept;

} // namespace corehost::localization

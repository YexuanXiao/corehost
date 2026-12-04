#pragma once

#include "console_config.hpp"

#include <Windows.h>

namespace corehost::config
{

// 控制台默认尺寸。COM handoff、defterm_entry、headless PTY 与 corehostw
// 未收到显式尺寸时都用这里的值，避免各入口各自硬编码。
inline constexpr COORD default_console_size{
    static_cast<SHORT>(default_initial_columns),
    static_cast<SHORT>(default_initial_rows),
};

} // namespace corehost::config

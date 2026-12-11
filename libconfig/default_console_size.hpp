#pragma once

#include "libinterop/cell_geometry.hpp"
#include "console_config.hpp"

namespace corehost::config
{
// 控制台默认尺寸。COM handoff、defterm_entry、headless PTY 与 corehostw
// 未收到显式尺寸时都用这里的值，避免各入口各自硬编码。
// libinterop 是最顶层依赖；这里使用内部单元格尺寸而不是 Win32 COORD。
inline constexpr interop::cell_extent default_console_size{
    interop::to_column_count(default_initial_columns),
    interop::to_row_count(default_initial_rows),
};
} // namespace corehost::config

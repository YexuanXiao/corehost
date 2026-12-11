#pragma once

#include "libcoreio/process_registry.hpp"
#include "libcoreio/condrv_io.hpp"
#include "libinterop/cell_geometry.hpp"
#include "win32/handle.hpp"

namespace corehost::comserver
{

// The COM handoff data needed to host a console session in corehost's own
// window. It deliberately has no WT/PTY fields: window mode completes CONNECT
// through the real-window console session instead of handing off to a terminal.
struct window_handoff_result
{
    win32::handle server;
    win32::handle event;
    win32::handle signal;
    coreio::io_msg connect{};
    interop::cell_extent size{};
    // ConDrv 协议状态：客户端进程表，由窗口会话在受理 CONNECT 时登记。
    coreio::process_registry processes;
};

// Registers the IConsoleHandoff COM class and waits for one inbox handoff.
// The returned result is then passed to window::window_connected_entry.
[[nodiscard]] window_handoff_result window_com_server_entry();

} // namespace corehost::comserver

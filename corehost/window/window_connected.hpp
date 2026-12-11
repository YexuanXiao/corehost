#pragma once

#include "libinterop/cell_geometry.hpp"
#include "libcoreio/condrv_io.hpp"
#include "libconfig/config.hpp"
#include "libcorewindow/console_control_transport.hpp"
#include "libcoreio/process_registry.hpp"
#include "win32/handle.hpp"

namespace corehost::window
{

// Hosts an already-negotiated console session (an existing ConDrv server and
// its pending CONNECT request) in the real terminal window. Used by the
// defterm fallback and by COM handoff's window mode; it never creates a client
// process or a second console server.
//
// Control 是控制事件 sink 的编译期策略（local_console_control 或
// handoff_console_control）。入口本身是模板，两个实例在 .cpp 里显式实例化，
// 这样调用方按流程选择策略，运行期没有类型判断。
template <typename Control>
void window_connected_entry(win32::handle_view server, coreio::process_registry &processes,
                            coreio::io_msg &initial_connect, const config::corehost_config &config,
                            win32::handle_view input_event, Control control);

} // namespace corehost::window

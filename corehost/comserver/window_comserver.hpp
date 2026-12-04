#pragma once

#include "condrv_io.hpp"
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
    coreio::io_msg connect{};
    short width{};
    short height{};
    unsigned long client_process_id{};
};

// Registers the IConsoleHandoff COM class and waits for one inbox handoff.
// The returned result is then passed to window::window_connected_entry.
[[nodiscard]] window_handoff_result window_com_server_entry();

} // namespace corehost::comserver

#pragma once

#include "config.hpp"
#include "condrv_io.hpp"
#include "win32/handle.hpp"

namespace corehost::window
{

// Hosts an already-negotiated console session (an existing ConDrv server and
// its pending CONNECT request) in the real terminal window. Used by the
// defterm fallback and by COM handoff's window mode; it never creates a client
// process or a second console server.
void window_connected_entry(win32::handle_view server, coreio::io_msg &initial_connect, short width, short height,
                            const config::corehost_config &config, win32::handle_view input_event);

} // namespace corehost::window

#pragma once

#include "conpty_app.hpp"

#include <utility>

#include "libconfig/default_console_size.hpp"
#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "libcoreio/win32_transport.hpp"

#include <cstddef>

namespace corehost::corepty
{

struct conpty_session_config
{
    interop::cell_extent size{};
    bool inherit_cursor{};
    config::text_measurement text_measurement{config::default_text_measurement};
    bool ambiguous_is_wide{};
};

// ConPTY entry composition. The old session/server assembly is gone; the
// production path is conpty_app.
template <typename Connection>
inline void run_conpty_session(Connection connection, coreio::process_registry &processes, win32::handle_view event,
                               win32::handle_view vt_in, win32::handle_view vt_out, win32::handle_view signal_pipe,
                               const conpty_session_config &config)
{
    const auto size = config.size.columns > 0 && config.size.rows > 0 ? config.size : config::default_console_size;

    win32::event transport_stop_event{win32::create_tag, true, false};
    coreio::win32_transport transport{connection.server, event, transport_stop_event.view()};
    conpty::conpty_app<coreio::win32_transport, Connection> app{transport,
                                                                processes,
                                                                std::move(connection),
                                                                vt_in,
                                                                vt_out,
                                                                signal_pipe,
                                                                event,
                                                                size,
                                                                config.text_measurement,
                                                                config.ambiguous_is_wide,
                                                                config.inherit_cursor};
    app.run();
}

} // namespace corehost::corepty

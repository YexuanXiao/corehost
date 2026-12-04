#pragma once

#include "conpty_app.hpp"

#include "default_console_size.hpp"
#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32_transport.hpp"

#include <cstddef>

namespace corehost::corepty
{

struct conpty_session_config
{
    short width{};
    short height{};
    bool inherit_cursor{};
    config::text_measurement text_measurement{config::default_text_measurement};
    bool ambiguous_is_wide{};
    unsigned long attached_process_id{};
};

// ConPTY entry composition. The old session/server assembly is gone; the
// production path is conpty_app.
template <typename Connection>
inline void run_conpty_session(Connection connection, win32::handle_view event, win32::handle_view vt_in,
                               win32::handle_view vt_out, win32::handle_view signal_pipe,
                               const conpty_session_config &config)
{
    const auto width = config.width > 0 ? config.width : config::default_console_size.X;
    const auto height = config.height > 0 ? config.height : config::default_console_size.Y;

    win32::event transport_stop{win32::create_tag, true, false};
    coreio::win32_transport transport{connection.server, event, transport_stop.view()};
    conpty::conpty_app<coreio::win32_transport, Connection> app{transport,
                                                                connection,
                                                                vt_in,
                                                                vt_out,
                                                                signal_pipe,
                                                                event,
                                                                width,
                                                                height,
                                                                config.text_measurement,
                                                                config.ambiguous_is_wide,
                                                                config.attached_process_id,
                                                                config.inherit_cursor};
    app.run();
}

} // namespace corehost::corepty

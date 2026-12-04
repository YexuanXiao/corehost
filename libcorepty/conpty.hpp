#pragma once

#include "session_loop.hpp"

#include "win32/handle.hpp"

#include <cassert>

namespace corehost::corepty
{

// Headless ConPTY entry: the ConDrv connection is created from the server by
// this process on the first CONNECT.
void conpty_entry(win32::handle_view server, win32::handle_view event, win32::handle_view vt_in,
                  win32::handle_view vt_out, win32::handle_view signal_pipe, short width, short height,
                  bool inherit_cursor, config::text_measurement text_measurement, bool ambiguous_is_wide = false)
{
    assert(vt_in.valid());
    assert(vt_out.valid());

    conpty_session_config config;
    config.width = width;
    config.height = height;
    config.inherit_cursor = inherit_cursor;
    config.text_measurement = text_measurement;
    config.ambiguous_is_wide = ambiguous_is_wide;
    run_conpty_session(coreio::server_connection{server}, event, vt_in, vt_out, signal_pipe, config);
}

// COM handoff entry: CONNECT was already accepted by inbox conhost, so use
// the exact \Input/\Output handles carried in the handoff instead of
// accepting a second pair.
void conpty_handoff_entry(win32::handle_view server, win32::handle_view event, win32::handle_view condrv_input,
                          win32::handle_view condrv_output, win32::handle_view vt_in, win32::handle_view vt_out,
                          win32::handle_view signal_pipe, short width, short height, unsigned long client_process_id,
                          bool inherit_cursor, config::text_measurement text_measurement,
                          bool ambiguous_is_wide = false)
{
    assert(vt_in.valid());
    assert(vt_out.valid());
    assert(condrv_input.valid());
    assert(condrv_output.valid());
    assert(signal_pipe.valid());

    conpty_session_config config;
    config.width = width;
    config.height = height;
    config.inherit_cursor = inherit_cursor;
    config.text_measurement = text_measurement;
    config.ambiguous_is_wide = ambiguous_is_wide;
    config.attached_process_id = client_process_id;
    run_conpty_session(coreio::fixed_connection{server, condrv_input, condrv_output}, event, vt_in, vt_out, signal_pipe,
                       config);
}

} // namespace corehost::corepty

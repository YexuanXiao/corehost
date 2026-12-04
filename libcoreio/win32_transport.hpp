#pragma once

#include "condrv_io.hpp"

#include "win32/handle.hpp"

#include <Windows.h>
#include <cassert>

namespace corehost::coreio
{

// Real ConDrv transport for run_server. The server handle and event are views;
// the session owns their lifetime.
class win32_transport
{
  public:
    win32_transport(win32::handle_view server, win32::handle_view event, win32::handle_view stop_event) noexcept
        : server_{server}, event_{event}, stop_event_{stop_event}
    {
        assert(server_.valid());
        assert(event_.valid());
        assert(stop_event_.valid());
    }

    [[nodiscard]] read_io_result read(CD_IO_COMPLETE *previous, io_msg &message)
    {
        return read_io_try(server_, previous, message);
    }

    void stop() const noexcept
    {
        (void)::SetEvent(stop_event_.get());
    }

    void cancel() const noexcept
    {
        (void)::CancelIoEx(server_.get(), nullptr);
    }

    void wait() const
    {
        assert(stop_event_.valid());
        assert(event_.valid());

        const HANDLE waits[] = {stop_event_.get(), event_.get()};
        const auto result = ::WaitForMultipleObjects(2, waits, FALSE, INFINITE);
        if (result == WAIT_OBJECT_0 || result == WAIT_OBJECT_0 + 1)
        {
            return;
        }
        win32::throw_last_error();
    }

  private:
    win32::handle_view server_;
    win32::handle_view event_;
    win32::handle_view stop_event_;
};

} // namespace corehost::coreio
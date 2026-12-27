#pragma once

#include "condrv_io.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/wait.hpp"

#include <Windows.h>
#include <cassert>

namespace corehost::coreio
{

// Real ConDrv transport for condrv_server_source. The server handle and event
// are views; the session owns their lifetime. input_event must be the same
// event registered as CD_IO_SERVER_INFORMATION.InputAvailableEvent.
class win32_transport
{
  public:
    win32_transport(win32::handle_view server, win32::event_view input_event, win32::event_view stop_event) noexcept
        : server_{server}, input_event_{input_event}, stop_event_{stop_event}
    {
        assert(server_.valid());
        assert(input_event_.valid());
        assert(stop_event_.valid());
    }

    [[nodiscard]] read_io_result read(CD_IO_COMPLETE *previous, io_msg &message)
    {
        return read_io_try(server_, previous, message);
    }

    void request_stop() const noexcept
    {
        stop_event_.set();
    }

    void cancel() const noexcept
    {
        (void)::CancelIoEx(server_.get(), nullptr);
    }

    void wait() const
    {
        assert(stop_event_.valid());
        assert(input_event_.valid());

        [[maybe_unused]] const auto result = win32::wait_any(stop_event_, input_event_, INFINITE);
        assert(result.signaled());
    }

  private:
    win32::handle_view server_;
    win32::event_view input_event_;
    win32::event_view stop_event_;
};

} // namespace corehost::coreio
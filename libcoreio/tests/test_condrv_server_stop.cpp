#include "condrv_server_source.hpp"
#include "win32_transport.hpp"

#include "ntapi/condrv.hpp"

#include <Windows.h>

#include <cstdio>
#include <cstdlib>

namespace
{
struct noop_handler
{
    [[nodiscard]] corehost::coreio::request_state handle(corehost::coreio::io_msg &) noexcept
    {
        return corehost::coreio::request_state::completed;
    }
};
} // namespace

int main()
{
    win32::handle server = condrv::create_server_handle();
    if (!server.valid())
    {
        std::fprintf(stderr, "server creation failed\n");
        return EXIT_FAILURE;
    }

    win32::event server_event{win32::create_tag, true, false};
    win32::event transport_stop{win32::create_tag, true, false};
    corehost::coreio::win32_transport transport{server.view(), server_event.view(), transport_stop.view()};
    noop_handler handler{};
    corehost::coreio::condrv_server_source<corehost::coreio::win32_transport, noop_handler> source{transport, handler};
    source.start();
    ::Sleep(100);
    // stop_and_join must wake the transport itself; the caller no longer has
    // to set the transport stop event before joining the source.
    source.stop_and_join();

    // A handler that suspends the first frame must not let the source submit
    // that frame's completion with the next READ_IO.
    struct pending_transport
    {
        int reads{};
        CD_IO_COMPLETE *previous[3]{};
        win32::event done{win32::create_tag, true, false};

        [[nodiscard]] corehost::coreio::read_io_result read(CD_IO_COMPLETE *prev, corehost::coreio::io_msg &) noexcept
        {
            previous[reads] = prev;
            ++reads;
            if (reads <= 2)
            {
                return corehost::coreio::read_io_result::got_message;
            }
            done.set();
            return corehost::coreio::read_io_result::disconnected;
        }
        void wait() noexcept
        {
        }
        void cancel() noexcept
        {
        }
    };
    struct pending_handler
    {
        int handled{};

        [[nodiscard]] corehost::coreio::request_state handle(corehost::coreio::io_msg &) noexcept
        {
            return handled++ == 0 ? corehost::coreio::request_state::pending
                                  : corehost::coreio::request_state::completed;
        }
    };

    pending_transport pending_transport_state;
    pending_handler pending_handler_state;
    corehost::coreio::condrv_server_source<pending_transport, pending_handler> pending_source{pending_transport_state,
                                                                                              pending_handler_state};
    pending_source.start();
    (void)win32::wait_one(pending_transport_state.done.view(), 2000);
    pending_source.stop_and_join();
    if (pending_transport_state.previous[0] != nullptr || pending_transport_state.previous[1] != nullptr ||
        pending_transport_state.previous[2] == nullptr)
    {
        std::fprintf(stderr, "pending source reused a suspended completion\n");
        return EXIT_FAILURE;
    }

    std::printf("condrv server stop passed\n");
    return EXIT_SUCCESS;
}

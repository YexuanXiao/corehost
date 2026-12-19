#pragma once

#include "console_connection_ingress.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"

#include "libcoreio/condrv_io.hpp"
#include "libcoreio/input_payload.hpp"

namespace corehost::conpty
{

// Routes one ConDrv message to the appropriate ingress. It does not own a
// server handle or a console session; the caller owns the frame lifetime.
template <typename Connection = coreio::server_connection,
          typename Surface = console::host_console_surface>
class console_server_ingress
{
  public:
    using connection_type = console_connection_ingress<Connection>;

    console_server_ingress(connection_type &connection, console::console_kernel_ingress<Surface> &kernel,
                           console_raw_ingress &raw, win32::handle_view server) noexcept
        : connection_{connection}, kernel_{kernel}, raw_{raw}, server_{server}
    {
    }

    console_server_ingress(const console_server_ingress &) = delete;
    console_server_ingress &operator=(const console_server_ingress &) = delete;

    [[nodiscard]] bool handle(coreio::io_msg &message)
    {
        switch (message.descriptor.Function)
        {
        case CONSOLE_IO_CONNECT:
        case CONSOLE_IO_CREATE_OBJECT:
        case CONSOLE_IO_CLOSE_OBJECT:
        case CONSOLE_IO_DISCONNECT:
            return connection_.handle(message);
        case CONSOLE_IO_RAW_WRITE: {
            coreio::input_payload_reader payload{server_};
            const auto bytes = payload.read(message, 0);
            kernel_.write_raw(std::span<const char>{reinterpret_cast<const char *>(bytes.data()), bytes.size()});
            coreio::prepare_completion(message, 0, bytes.size());
            return true;
        }
        case CONSOLE_IO_RAW_READ:
            return raw_.handle_raw_read(message);
        case CONSOLE_IO_USER_DEFINED:
            return kernel_.handle_api(message);
        default:
            coreio::prepare_completion(message, coreio::error::status_illegal_function);
            return true;
        }
    }

    [[nodiscard]] bool complete_pending()
    {
        return raw_.complete_pending();
    }

    [[nodiscard]] bool pending_api() const noexcept
    {
        return kernel_.pending_api();
    }

    [[nodiscard]] bool cancel_api(coreio::io_msg &message) noexcept
    {
        return kernel_.cancel_api(message);
    }

  private:
    connection_type &connection_;
    console::console_kernel_ingress<Surface> &kernel_;
    console_raw_ingress &raw_;
    win32::handle_view server_;
};

} // namespace corehost::conpty
#pragma once

#include "console_connection_ingress.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"

#include "libcoreio/condrv_io.hpp"
#include "libcoreio/input_payload.hpp"

#include <cassert>

namespace corehost::consolehost
{

// Routes one ConDrv message to the appropriate ingress. It does not own a
// server handle or a console session; the caller owns the frame lifetime.
template <typename Connection, typename Surface>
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
        last_pending_api_ = false;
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
        case CONSOLE_IO_RAW_FLUSH:
            kernel_.flush_input(message);
            return true;
        case CONSOLE_IO_USER_DEFINED:
            if (kernel_.handle_api(message))
            {
                return true;
            }
            last_pending_api_ = true;
            return false;
        default:
            coreio::prepare_completion(message, coreio::error::status_illegal_function);
            return true;
        }
    }

    [[nodiscard]] bool complete_pending(coreio::io_msg &message)
    {
        return raw_.complete_pending(message);
    }

    [[nodiscard]] bool pending_api() const noexcept
    {
        return last_pending_api_;
    }

    [[nodiscard]] consoleapi::pending_read_kind pending_kind() const noexcept
    {
        return kernel_.pending_kind();
    }

    [[nodiscard]] bool raw_line_mode() const noexcept
    {
        return raw_.line_input_mode();
    }

    // Large outputs have already been placed in the request's output payload.
    // Write them to the client before the completion is submitted, matching
    // conhost's ReleaseMessageBuffers/WriteOutput ordering. Small outputs stay
    // in the fixed completion Write.Data path.
    void flush_output(coreio::io_msg &message)
    {
        if (!message.output_external || message.complete.IoStatus.Status < 0)
        {
            return;
        }

        const auto bytes = static_cast<std::size_t>(message.complete.IoStatus.Information);
        if (bytes == 0)
        {
            return;
        }
        if (bytes > message.output_payload.size())
        {
            message.complete.IoStatus.Status = coreio::error::status_invalid_parameter;
            message.complete.Write.Data = nullptr;
            message.complete.Write.Size = 0;
            return;
        }

        // A request with large output can only exist on a live server.
        assert(server_.valid());
        coreio::write_output(server_, message.descriptor.Identifier, message.output_offset,
                             std::span<const BYTE>{message.output_payload.data(), bytes});
    }

    void terminate_api(coreio::io_msg &message, consoleapi::pending_read_kind kind, LONG status) noexcept
    {
        kernel_.terminate_api(message, kind, status);
    }

    void terminate_raw(coreio::io_msg &message, LONG status) noexcept
    {
        raw_.terminate_pending(message, status);
    }

    [[nodiscard]] bool close_input_handle(std::uintptr_t object) noexcept
    {
        return kernel_.close_input_handle(object);
    }

    void close_process(std::uintptr_t process) noexcept
    {
        kernel_.close_process(process);
    }

  private:
    connection_type &connection_;
    console::console_kernel_ingress<Surface> &kernel_;
    console_raw_ingress &raw_;
    win32::handle_view server_;
    bool last_pending_api_{};
};

} // namespace corehost::consolehost
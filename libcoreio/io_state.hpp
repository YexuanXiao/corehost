#pragma once

#include "condrv_io.hpp"
#include "console_server_msg.hpp"
#include "process_registry.hpp"

#include "ntapi/condrv.hpp"
#include "os/Console/conmsgl1.h"
#include "win32/handle.hpp"

#include <Windows.h>

namespace corehost::coreio
{

// ConDrv connection and object state: the first CONNECT accepts the shared
// \Input/\Output handles, later CONNECTs join the same console, and
// CREATE/CLOSE_OBJECT maintain the client-visible object ids used by Console
// API dispatch.
//
// The connection source is a policy: server_connection asks ConDrv to accept
// the client's handles, while fixed_connection is for an already accepted pair.
struct server_connection
{
    win32::handle_view server;
};

struct fixed_connection
{
    win32::handle_view server;
    win32::handle_view input;
    win32::handle_view output;
};

template <typename Connection>
class io_state
{
  public:
    enum class object_kind
    {
        unknown,
        input,
        output,
        alternate_output,
    };

    io_state(Connection connection, process_registry &processes) noexcept
        : connection_{connection}, processes_{processes}
    {
        if constexpr (requires { connection_.input; })
        {
            // A COM handoff already completed CONNECT in inbox conhost.
            input_id_ = reinterpret_cast<ULONG_PTR>(connection_.input.get());
            output_id_ = reinterpret_cast<ULONG_PTR>(connection_.output.get());
            accepted_ = true;
        }
    }

    [[nodiscard]] win32::handle_view input() const noexcept
    {
        if constexpr (requires { connection_.input; })
        {
            return connection_.input;
        }
        else
        {
            return input_.view();
        }
    }

    [[nodiscard]] win32::handle_view output() const noexcept
    {
        if constexpr (requires { connection_.output; })
        {
            return connection_.output;
        }
        else
        {
            return output_.view();
        }
    }

    [[nodiscard]] ULONG_PTR input_id() const noexcept
    {
        return input_id_;
    }

    [[nodiscard]] ULONG_PTR output_id() const noexcept
    {
        return output_id_;
    }

    [[nodiscard]] ULONG_PTR alternate_output_id() const noexcept
    {
        return alternate_output_id_;
    }

    [[nodiscard]] bool connected() const noexcept
    {
        return accepted_;
    }

    void handle_connect(io_msg &message)
    {
        const auto pid = static_cast<DWORD>(message.descriptor.Process);
        DWORD group = pid;
        if (const auto *info = server_info(message))
        {
            if (info->ProcessGroupId != 0)
            {
                group = info->ProcessGroupId;
            }
        }
        processes_.add(pid, group);

        if (!connected())
        {
            if constexpr (requires { connection_.input; })
            {
                input_id_ = reinterpret_cast<ULONG_PTR>(connection_.input.get());
                output_id_ = reinterpret_cast<ULONG_PTR>(connection_.output.get());
                accepted_ = true;
                prepare_connection_completion(message, connection_.input, connection_.output,
                                              static_cast<ULONG_PTR>(pid));
                return;
            }
            else
            {
                accept_connection(connection_.server, message, input_, output_);
                input_id_ = reinterpret_cast<ULONG_PTR>(input_.get());
                output_id_ = reinterpret_cast<ULONG_PTR>(output_.get());
                accepted_ = true;
                return;
            }
        }

        prepare_connection_completion(message, input(), output(), static_cast<ULONG_PTR>(pid));
    }

    void handle_disconnect(io_msg &message) noexcept
    {
        processes_.remove(static_cast<DWORD>(message.descriptor.Process));
        prepare_completion(message);
    }

    bool handle_create_object(io_msg &message)
    {
        if (message.descriptor.InputSize < sizeof(CD_CREATE_OBJECT_INFORMATION))
        {
            prepare_completion(message, error::status_invalid_parameter);
            return true;
        }

        const auto *request = reinterpret_cast<const CD_CREATE_OBJECT_INFORMATION *>(message.body);
        auto type = request->ObjectType;
        if (type == CD_IO_OBJECT_TYPE_GENERIC)
        {
            const auto access = request->DesiredAccess & (GENERIC_READ | GENERIC_WRITE);
            if (access == GENERIC_READ)
            {
                type = CD_IO_OBJECT_TYPE_CURRENT_INPUT;
            }
            else if (access == GENERIC_WRITE)
            {
                type = CD_IO_OBJECT_TYPE_CURRENT_OUTPUT;
            }
        }

        win32::handle created;
        switch (type)
        {
        case CD_IO_OBJECT_TYPE_CURRENT_INPUT:
            created = condrv::create_client_handle(connection_.server, u"\\Input");
            input_id_ = reinterpret_cast<ULONG_PTR>(created.get());
            break;
        case CD_IO_OBJECT_TYPE_CURRENT_OUTPUT:
            created = condrv::create_client_handle(connection_.server, u"\\Output");
            output_id_ = reinterpret_cast<ULONG_PTR>(created.get());
            break;
        case CD_IO_OBJECT_TYPE_NEW_OUTPUT:
            created = condrv::create_client_handle(connection_.server, u"\\Output");
            alternate_output_id_ = reinterpret_cast<ULONG_PTR>(created.get());
            break;
        default:
            prepare_completion(message, error::status_invalid_parameter);
            return true;
        }

        prepare_completion(message, 0, reinterpret_cast<ULONG_PTR>(created.release()));
        return true;
    }

    void handle_close_object(io_msg &message) noexcept
    {
        const auto id = message.descriptor.Object;
        if (id != 0 && id == input_id_)
        {
            input_id_ = 0;
        }
        if (id != 0 && id == output_id_)
        {
            output_id_ = 0;
        }
        if (id != 0 && id == alternate_output_id_)
        {
            alternate_output_id_ = 0;
        }
        prepare_completion(message);
    }

  private:
    Connection connection_;
    win32::handle input_;
    win32::handle output_;
    process_registry &processes_;
    ULONG_PTR input_id_{};
    ULONG_PTR output_id_{};
    ULONG_PTR alternate_output_id_{};
    bool accepted_{};
};

} // namespace corehost::coreio

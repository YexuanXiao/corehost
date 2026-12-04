#pragma once

#include "console_kernel.hpp"
#include "io_state.hpp"

#include <Windows.h>

#include <concepts>

namespace corehost::conpty
{

// Connection/object part of the ConDrv server API. It owns the io_state that
// maps client object ids to input/output handles and injects the resulting ids
// into console_api. Raw reads and cooked line editing are intentionally not
// part of this class.
template <typename Connection = coreio::server_connection>
class console_connection_ingress
{
  public:
    console_connection_ingress(win32::handle_view server, console::console_kernel &kernel) noexcept
        requires(std::same_as<Connection, coreio::server_connection>)
        : kernel_{kernel}, state_{Connection{server}, kernel.processes()}
    {
    }

    explicit console_connection_ingress(Connection connection, console::console_kernel &kernel) noexcept
        : kernel_{kernel}, state_{connection, kernel.processes()}
    {
        if constexpr (requires { connection.input; })
        {
            update_api();
        }
    }

    console_connection_ingress(const console_connection_ingress &) = delete;
    console_connection_ingress &operator=(const console_connection_ingress &) = delete;

    [[nodiscard]] bool handle(coreio::io_msg &message)
    {
        switch (message.descriptor.Function)
        {
        case CONSOLE_IO_CONNECT:
            state_.handle_connect(message);
            update_api();
            return true;
        case CONSOLE_IO_CREATE_OBJECT:
            if (!state_.handle_create_object(message))
            {
                return false;
            }
            update_api();
            return true;
        case CONSOLE_IO_CLOSE_OBJECT:
            state_.handle_close_object(message);
            update_api();
            return true;
        case CONSOLE_IO_DISCONNECT:
            state_.handle_disconnect(message);
            return true;
        default:
            return false;
        }
    }

    [[nodiscard]] bool connected() const noexcept
    {
        return state_.connected();
    }

  private:
    void update_api() noexcept
    {
        // ConDrv 的输入/输出对象在连接与对象创建/关闭时变化，五者总是一起变；
        // 用一次调用交给 api，避免它看到半更新的组合（iomodel.md §10.1）。
        typename consoleapi::console_api::console_objects objects;
        objects.input_object = state_.input_id();
        objects.input_handle = reinterpret_cast<std::uintptr_t>(state_.input().get());
        objects.output_object = state_.output_id();
        objects.output_handle = reinterpret_cast<std::uintptr_t>(state_.output().get());
        objects.alternate_object = state_.alternate_output_id();
        kernel_.api().update_objects(objects);
    }

    console::console_kernel &kernel_;
    coreio::io_state<Connection> state_;
};

} // namespace corehost::conpty

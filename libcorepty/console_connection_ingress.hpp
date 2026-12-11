#pragma once

#include "libcoreio/condrv_objects.hpp"
#include "libcoreio/io_state.hpp"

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
    console_connection_ingress(win32::handle_view server, coreio::process_registry &processes,
                               coreio::condrv_objects &objects) noexcept
        requires(std::same_as<Connection, coreio::server_connection>)
        : objects_{objects}, state_{Connection{server}, processes}
    {
    }

    explicit console_connection_ingress(Connection connection, coreio::process_registry &processes,
                                        coreio::condrv_objects &objects) noexcept
        : objects_{objects}, state_{std::move(connection), processes}
    {
        // fixed connection 构造时句柄已经可用，立即发布；server connection 此时
        // 句柄为空，写进去的也是 0（与 objects_ 初值一致），等 accept 后再更新。
        update_api();
    }

    console_connection_ingress(const console_connection_ingress &) = delete;
    console_connection_ingress &operator=(const console_connection_ingress &) = delete;

    // CONNECT 的严格顺序：登记 → 初始化 → 分配句柄并完成（state_analysis.md 4.3）。
    // 三步各自一个入口，调用方按顺序显式调用，不用回调。
    // handle() 只用于"首连接不需要初始化"的路径，内部仍是同两步。
    void register_connect(coreio::io_msg &message) noexcept
    {
        state_.register_client(message);
    }

    void accept_connect(coreio::io_msg &message)
    {
        state_.accept_client(message);
        update_api();
    }

    void handle_connect(coreio::io_msg &message)
    {
        register_connect(message);
        accept_connect(message);
    }

    [[nodiscard]] bool handle(coreio::io_msg &message)
    {
        switch (message.descriptor.Function)
        {
        case CONSOLE_IO_CONNECT:
            handle_connect(message);
            return true;
        case CONSOLE_IO_CREATE_OBJECT:
            state_.handle_create_object(message);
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
        // 这些事件本来就少，无条件整体写入，不做逐字段比较。
        const auto input_object = state_.input_id();
        const auto input_handle = reinterpret_cast<std::uintptr_t>(state_.input().get());
        const auto output_object = state_.output_id();
        const auto output_handle = reinterpret_cast<std::uintptr_t>(state_.output().get());
        const auto alternate_object = state_.alternate_output_id();
        objects_.input_object = input_object;
        objects_.input_handle = input_handle;
        objects_.output_object = output_object;
        objects_.output_handle = output_handle;
        objects_.alternate_object = alternate_object;
        LOG2("console objects in=%llu/%p out=%llu/%p alt=%llu", static_cast<unsigned long long>(input_object),
             reinterpret_cast<void *>(input_handle), static_cast<unsigned long long>(output_object),
             reinterpret_cast<void *>(output_handle), static_cast<unsigned long long>(alternate_object));
    }

    coreio::condrv_objects &objects_;
    coreio::io_state<Connection> state_;
};

} // namespace corehost::conpty

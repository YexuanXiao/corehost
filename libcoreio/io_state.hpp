#pragma once

#include "condrv_io.hpp"
#include "console_server_msg.hpp"
#include "process_registry.hpp"

#include "ntapi/condrv.hpp"
#include "os/Console/conmsgl1.h"
#include "win32/handle.hpp"

#include <Windows.h>

#include <cassert>
#include <cstdint>
#include <utility>

namespace corehost::coreio
{

// ConDrv 连接。两种 connection 通过同一组成员函数表达差异，io_state 不再用
// requires/if constexpr 探测它们的形状（见 state_analysis.md 2.6）。
//
// 统一接口：
//   static constexpr bool already_connected  构造时是否已有可用的 input/output
//   void connect(io_msg &, DWORD pid)        完成 CONNECT（server 走 IOCTL，fixed 只填完成）
//   win32::handle_view input_handle() const
//   win32::handle_view output_handle() const
//   win32::handle_view server                 后续 CREATE_OBJECT 需要
struct server_connection
{
    static constexpr bool already_connected = false;

    win32::handle_view server;
    // accept_connection 通过出参返回客户端 I/O 句柄；由 io_state 持有到连接结束。
    win32::handle input;
    win32::handle output;

    void connect(io_msg &message, DWORD client_pid) noexcept
    {
        (void)client_pid;
        accept_connection(server, message, input, output);
    }

    [[nodiscard]] win32::handle_view input_handle() const noexcept
    {
        return input.view();
    }

    [[nodiscard]] win32::handle_view output_handle() const noexcept
    {
        return output.view();
    }
};

// COM handoff 已经完成 CONNECT：句柄是借用的视图，只需补完成包。
struct fixed_connection
{
    static constexpr bool already_connected = true;

    win32::handle_view server;
    win32::handle_view input;
    win32::handle_view output;

    void connect(io_msg &message, DWORD client_pid) const noexcept
    {
        prepare_connection_completion(message, input, output, static_cast<ULONG_PTR>(client_pid));
    }

    [[nodiscard]] win32::handle_view input_handle() const noexcept
    {
        return input;
    }

    [[nodiscard]] win32::handle_view output_handle() const noexcept
    {
        return output;
    }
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
        : connection_{std::move(connection)}, processes_{processes}
    {
        if constexpr (Connection::already_connected)
        {
            // COM handoff already completed CONNECT in inbox conhost.
            input_id_ = reinterpret_cast<std::uintptr_t>(connection_.input_handle().get());
            output_id_ = reinterpret_cast<std::uintptr_t>(connection_.output_handle().get());
            accepted_ = true;
        }
    }

    [[nodiscard]] win32::handle_view input() const noexcept
    {
        return connection_.input_handle();
    }

    [[nodiscard]] win32::handle_view output() const noexcept
    {
        return connection_.output_handle();
    }

    [[nodiscard]] std::uintptr_t input_id() const noexcept
    {
        return input_id_;
    }

    [[nodiscard]] std::uintptr_t output_id() const noexcept
    {
        return output_id_;
    }

    [[nodiscard]] std::uintptr_t alternate_output_id() const noexcept
    {
        return alternate_output_id_;
    }

    [[nodiscard]] bool connected() const noexcept
    {
        return accepted_;
    }

    // CONNECT 的三个原子步骤（顺序固定，见 state_analysis.md 4.3）：
    //   1. register_client  登记 pid 与进程组（P5.2）
    //   2. 调用方在两步之间做控制台初始化（P6）
    //   3. accept_client    分配句柄并准备完成（P5.3）
    // 三者不可合并、不可换序。
    void register_client(io_msg &message) noexcept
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
    }

    void accept_client(io_msg &message)
    {
        const auto pid = static_cast<DWORD>(message.descriptor.Process);
        // 顺序不变量：accept 之前必须已经 register（见 state_analysis.md 4.3）。
        assert(processes_.contains(pid));

        if (!connected())
        {
            // 差异全部封装在 connection 的 connect() 里：server 走 ConDrv IOCTL，
            // fixed 只补完成包。这里只负责记下句柄 id 与状态。
            connection_.connect(message, pid);
            input_id_ = reinterpret_cast<std::uintptr_t>(connection_.input_handle().get());
            output_id_ = reinterpret_cast<std::uintptr_t>(connection_.output_handle().get());
            accepted_ = true;
            return;
        }

        prepare_connection_completion(message, input(), output(), static_cast<ULONG_PTR>(pid));
    }

    void handle_disconnect(io_msg &message) noexcept
    {
        processes_.remove(static_cast<DWORD>(message.descriptor.Process));
        prepare_completion(message);
    }

    void handle_create_object(io_msg &message)
    {
        if (message.descriptor.InputSize < sizeof(CD_CREATE_OBJECT_INFORMATION))
        {
            prepare_completion(message, error::status_invalid_parameter);
            coreio::complete_io(connection_.server, message.complete);
            return;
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
            input_id_ = reinterpret_cast<std::uintptr_t>(created.get());
            break;
        case CD_IO_OBJECT_TYPE_CURRENT_OUTPUT:
            created = condrv::create_client_handle(connection_.server, u"\\Output");
            output_id_ = reinterpret_cast<std::uintptr_t>(created.get());
            break;
        case CD_IO_OBJECT_TYPE_NEW_OUTPUT:
            // 单 screen buffer 模型：不创建独立 buffer，也不打开新的 console
            // object；只复制当前 output handle，所有别名指向同一个后端对象。
            // 返回值仍是独立 handle，CloseHandle 不会影响原始 output handle。
            created = win32::duplicate_handle(connection_.output_handle());
            alternate_output_id_ = reinterpret_cast<std::uintptr_t>(created.get());
            break;
        default:
            prepare_completion(message, error::status_invalid_parameter);
            coreio::complete_io(connection_.server, message.complete);
            return;
        }

        prepare_completion(message, 0, reinterpret_cast<ULONG_PTR>(created.get()));
        // CREATE_OBJECT 的 handle 立即提交，避免把它的所有权推迟到下一次
        // READ_IO；只有完成 IOCTL 成功后才把 handle 交给客户端。
        coreio::complete_io(connection_.server, message.complete);
        created.release();
    }

    void handle_close_object(io_msg &message) noexcept
    {
        const auto id = static_cast<std::uintptr_t>(message.descriptor.Object);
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
    process_registry &processes_;
    // 客户端可见的对象 id（= 句柄值）：与 condrv_objects 统一用 uintptr_t。
    std::uintptr_t input_id_{};
    std::uintptr_t output_id_{};
    std::uintptr_t alternate_output_id_{};
    bool accepted_{};
};

} // namespace corehost::coreio

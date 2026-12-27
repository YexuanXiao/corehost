#pragma once

#include "condrv_io.hpp"
#include "console_server_msg.hpp"
#include "process_registry.hpp"

#include "ntapi/condrv.hpp"
#include "os/Console/conmsgl1.h"
#include "win32/handle.hpp"

#include <Windows.h>

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <utility>
#include <vector>

namespace corehost::coreio
{

// ConDrv 连接。两种 connection 通过同一组成员函数表达差异。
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
    io_state(Connection connection, process_registry &processes)
        : connection_{std::move(connection)}, processes_{processes}
    {
        if constexpr (Connection::already_connected)
        {
            // COM handoff already completed the first CONNECT. The borrowed
            // pair belongs to the first registered process; later CONNECTs on
            // the retained server handle get their own pair.
            assert(!processes_.processes().empty());
            const auto initial_process = static_cast<DWORD>(processes_.processes().front());
            publish_initial_ids(initial_process);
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

    [[nodiscard]] const std::vector<std::uintptr_t> &input_ids() const noexcept
    {
        return input_ids_;
    }

    [[nodiscard]] const std::vector<std::uintptr_t> &output_ids() const noexcept
    {
        return output_ids_;
    }

    [[nodiscard]] const std::vector<std::uintptr_t> &alternate_output_ids() const noexcept
    {
        return alternate_output_ids_;
    }

    [[nodiscard]] bool connected() const noexcept
    {
        return accepted_;
    }

    // CONNECT 的三个原子步骤：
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
        // 顺序不变量：accept 之前必须已经 register。
        assert(processes_.contains(pid));

        if (!connected())
        {
            // 差异全部封装在 connection 的 connect() 里：server 走 ConDrv IOCTL，
            // fixed 只补完成包。这里只负责记下句柄 id 与状态。
            connection_.connect(message, pid);
            publish_initial_ids(pid);
            accepted_ = true;
            return;
        }

        // Each later process gets its own initial input/output handle pair.
        create_process_connection(pid, message);
    }

    void handle_disconnect(io_msg &message) noexcept
    {
        const auto pid = static_cast<DWORD>(message.descriptor.Process);
        processes_.remove(pid);
        remove_process_handles(pid);
        remove_process_connections(pid);
        if (processes_.size() == 0)
        {
            clear_handles();
        }
        prepare_completion(message);
    }

    void handle_create_object(io_msg &message)
    {
        if (message.descriptor.InputSize < sizeof(CD_CREATE_OBJECT_INFORMATION))
        {
            prepare_completion(message, error::status_invalid_parameter);
            (void)coreio::complete_io(connection_.server, message.complete);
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
        bool is_input = false;
        bool is_output = false;
        bool is_alternate = false;
        const auto owner = static_cast<DWORD>(message.descriptor.Process);
        switch (type)
        {
        case CD_IO_OBJECT_TYPE_CURRENT_INPUT:
            created = condrv::create_client_handle(connection_.server, u"\\Input");
            input_ids_.push_back(reinterpret_cast<std::uintptr_t>(created.get()));
            owned_handles_.push_back(owned_handle{reinterpret_cast<std::uintptr_t>(created.get()), owner});
            is_input = true;
            break;
        case CD_IO_OBJECT_TYPE_CURRENT_OUTPUT:
            created = condrv::create_client_handle(connection_.server, u"\\Output");
            output_ids_.push_back(reinterpret_cast<std::uintptr_t>(created.get()));
            owned_handles_.push_back(owned_handle{reinterpret_cast<std::uintptr_t>(created.get()), owner});
            is_output = true;
            break;
        case CD_IO_OBJECT_TYPE_NEW_OUTPUT:
            // 单 screen buffer 模型：不创建独立 buffer，也不打开新的 console
            // object；只复制当前 output handle，所有别名指向同一个后端对象。
            // 返回值仍是独立 handle，CloseHandle 不会影响原始 output handle。
            created = win32::duplicate_handle(connection_.output_handle());
            output_ids_.push_back(reinterpret_cast<std::uintptr_t>(created.get()));
            alternate_output_ids_.push_back(reinterpret_cast<std::uintptr_t>(created.get()));
            owned_handles_.push_back(owned_handle{reinterpret_cast<std::uintptr_t>(created.get()), owner});
            is_output = true;
            is_alternate = true;
            break;
        default:
            prepare_completion(message, error::status_invalid_parameter);
            (void)coreio::complete_io(connection_.server, message.complete);
            return;
        }

        const auto id = reinterpret_cast<std::uintptr_t>(created.get());
        assert(id != 0);
        prepare_completion(message, 0, id);
        // CREATE_OBJECT 的 handle 立即提交，避免把它的所有权推迟到下一次
        // READ_IO；只有完成 IOCTL 成功后才把 handle 交给客户端。
        if (!coreio::complete_io(connection_.server, message.complete))
        {
            if (is_input)
            {
                input_ids_.pop_back();
            }
            if (is_output)
            {
                output_ids_.pop_back();
            }
            if (is_alternate)
            {
                alternate_output_ids_.pop_back();
            }
            owned_handles_.pop_back();
            return;
        }

        if (is_input)
        {
            input_id_ = id;
        }
        created.release();
    }

    void handle_close_object(io_msg &message) noexcept
    {
        const auto id = static_cast<std::uintptr_t>(message.descriptor.Object);
        if (id != 0)
        {
            remove_handle(id);
        }
        prepare_completion(message);
    }

  private:
    struct owned_handle
    {
        std::uintptr_t id{};
        DWORD process{};
    };

    struct process_connection
    {
        DWORD process{};
        win32::handle input;
        win32::handle output;
    };

    void create_process_connection(DWORD pid, io_msg &message)
    {
        win32::handle input_handle = condrv::create_client_handle(connection_.server, u"\\Input");
        win32::handle output_handle = condrv::create_client_handle(connection_.server, u"\\Output");
        const auto new_input_id = reinterpret_cast<std::uintptr_t>(input_handle.get());
        const auto new_output_id = reinterpret_cast<std::uintptr_t>(output_handle.get());
        assert(new_input_id != 0 && new_output_id != 0);
        input_ids_.push_back(new_input_id);
        output_ids_.push_back(new_output_id);
        owned_handles_.push_back(owned_handle{new_input_id, pid});
        owned_handles_.push_back(owned_handle{new_output_id, pid});
        process_connections_.push_back(process_connection{pid, std::move(input_handle), std::move(output_handle)});
        input_id_ = new_input_id;
        prepare_connection_completion(message, process_connections_.back().input.view(),
                                      process_connections_.back().output.view(), static_cast<ULONG_PTR>(pid));
    }

    void publish_initial_ids(DWORD owner = 0)
    {
        input_id_ = reinterpret_cast<std::uintptr_t>(connection_.input_handle().get());
        assert(input_id_ != 0);
        if (std::ranges::find(input_ids_, input_id_) == input_ids_.end())
        {
            input_ids_.push_back(input_id_);
        }

        const auto output_id = reinterpret_cast<std::uintptr_t>(connection_.output_handle().get());
        assert(output_id != 0);
        if (std::ranges::find(output_ids_, output_id) == output_ids_.end())
        {
            output_ids_.push_back(output_id);
        }

        if (owner != 0)
        {
            owned_handles_.push_back(owned_handle{input_id_, owner});
            owned_handles_.push_back(owned_handle{output_id, owner});
        }
    }

    static void erase_id(std::vector<std::uintptr_t> &ids, std::uintptr_t id) noexcept
    {
        ids.erase(std::remove(ids.begin(), ids.end(), id), ids.end());
    }

    void remove_id_from_lists(std::uintptr_t id) noexcept
    {
        erase_id(input_ids_, id);
        erase_id(output_ids_, id);
        erase_id(alternate_output_ids_, id);
        if (input_id_ == id)
        {
            input_id_ = input_ids_.empty() ? 0 : input_ids_.back();
        }
    }

    void remove_handle(std::uintptr_t id) noexcept
    {
        remove_id_from_lists(id);
        std::erase_if(owned_handles_, [&](const owned_handle &handle) { return handle.id == id; });
    }

    void remove_process_handles(DWORD process) noexcept
    {
        for (auto it = owned_handles_.begin(); it != owned_handles_.end();)
        {
            if (it->process != process)
            {
                ++it;
                continue;
            }
            const auto id = it->id;
            it = owned_handles_.erase(it);
            remove_id_from_lists(id);
        }
    }

    void remove_process_connections(DWORD process) noexcept
    {
        std::erase_if(process_connections_,
                      [&](const process_connection &connection) { return connection.process == process; });
    }

    void clear_handles() noexcept
    {
        input_ids_.clear();
        output_ids_.clear();
        alternate_output_ids_.clear();
        owned_handles_.clear();
        process_connections_.clear();
        input_id_ = 0;
    }

    Connection connection_;
    process_registry &processes_;
    // 客户端可见的对象 id（= 句柄值）：与 condrv_objects 统一用 uintptr_t。
    std::uintptr_t input_id_{};
    // All currently open client input/output handle ids. condrv_objects
    // publishes read-only views of these lists; io_state remains the owner.
    std::vector<std::uintptr_t> input_ids_;
    std::vector<std::uintptr_t> output_ids_;
    std::vector<std::uintptr_t> alternate_output_ids_;
    std::vector<owned_handle> owned_handles_;
    std::vector<process_connection> process_connections_;
    bool accepted_{};
};

} // namespace corehost::coreio

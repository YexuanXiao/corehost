#pragma once

#include "console_server_ingress.hpp"

#include "win32/handle.hpp"
#include "utility/log.hpp"

#include <Windows.h>

#include <list>
#include <utility>

namespace corehost::consolehost
{

struct frame_completion_sink
{
    win32::handle_view server{};
    void (*submit)(win32::handle_view, coreio::io_msg &) = nullptr;

    void operator()(coreio::io_msg &message) const
    {
        assert(submit);
        submit(server, message);
    }
};

inline void submit_frame_completion(win32::handle_view server, coreio::io_msg &message)
{
    // WaitBlock::Notify ignores CompleteIo failure: the client pipe may already
    // be closed. Do the same for a pending notification.
    coreio::complete_io(server, message.complete, coreio::completion_notification);
}

enum class pending_kind : std::uint8_t
{
    raw,
    console_read,
    console_read_unbuffered,
    console_input,
};

// 处理一帧；处理不了（RAW_READ / ReadConsoleInput 等要挂起）就复制 message
// 到 pending request，等输入就绪后由 complete_pending 补完。source 不再等待
// 请求完成，pending 请求自己持有完成所需的消息。
template <typename Connection, typename Surface>
class console_server_frame_pump
{
  public:
    using ingress_type = console_server_ingress<Connection, Surface>;

    console_server_frame_pump(ingress_type &ingress, frame_completion_sink completion)
        : ingress_{ingress}, completion_{completion}
    {
    }

    console_server_frame_pump(const console_server_frame_pump &) = delete;
    console_server_frame_pump &operator=(const console_server_frame_pump &) = delete;

    [[nodiscard]] coreio::request_state handle(coreio::io_msg &message)
    {
        bool closing_input = false;
        if (message.descriptor.Function == CONSOLE_IO_CLOSE_OBJECT)
        {
            closing_input = ingress_.close_input_handle(message.descriptor.Object);
        }
        else if (message.descriptor.Function == CONSOLE_IO_DISCONNECT)
        {
            ingress_.close_process(message.descriptor.Process);
        }

        const bool completed = ingress_.handle(message);
        if (completed)
        {
            flush_output(message);
            if (message.descriptor.Function == CONSOLE_IO_CLOSE_OBJECT)
            {
                // conhost's _CloseInputHandle notifies waiters on the shared
                // input buffer, not only readers using the closed handle.
                if (closing_input)
                {
                    terminate_input(consoleapi::read_termination::handle_closing);
                }
                else
                {
                    terminate_object(message.descriptor.Object);
                }
            }
            else if (message.descriptor.Function == CONSOLE_IO_DISCONNECT)
            {
                terminate_process(message.descriptor.Process);
            }
            return coreio::request_state::completed;
        }

        const auto api = ingress_.pending_api();
        pending_.emplace_back();
        auto &pending = pending_.back();
        pending.message = std::move(message);
        pending.kind = api ? from_api_kind(ingress_.pending_kind()) : pending_kind::raw;
        pending.raw_line = !api && ingress_.raw_line_mode();
        return coreio::request_state::pending;
    }

    void complete_pending()
    {
        while (!pending_.empty())
        {
            auto &front = pending_.front();
            const bool completed = front.kind != pending_kind::raw ? ingress_.handle(front.message)
                                                                   : ingress_.complete_pending(front.message);
            if (!completed)
            {
                if (front.kind == pending_kind::raw)
                {
                    front.raw_line = ingress_.raw_line_mode();
                }
                else
                {
                    front.kind = from_api_kind(ingress_.pending_kind());
                }
                return;
            }

            flush_output(front.message);
            finish(front.message);
            pending_.pop_front();
        }
    }

    [[nodiscard]] bool pending() const noexcept
    {
        return !pending_.empty();
    }

    void terminate_input(consoleapi::read_termination reason)
    {
        for (auto it = pending_.begin(); it != pending_.end();)
        {
            if (!terminates(it->kind, it->raw_line, reason))
            {
                ++it;
                continue;
            }

            LONG status = coreio::error::status_alerted;
            if (reason == consoleapi::read_termination::thread_dying)
            {
                status = coreio::error::status_thread_terminating;
            }
            it = terminate_entry(it, status);
        }
    }

    void terminate_object(ULONG_PTR object)
    {
        if (object == 0)
        {
            return;
        }
        for (auto it = pending_.begin(); it != pending_.end();)
        {
            if (it->message.descriptor.Object != object)
            {
                ++it;
                continue;
            }
            it = terminate_entry(it, coreio::error::status_alerted);
        }
    }

    void terminate_process(ULONG_PTR process)
    {
        if (process == 0)
        {
            return;
        }
        for (auto it = pending_.begin(); it != pending_.end();)
        {
            if (it->message.descriptor.Process != process)
            {
                ++it;
                continue;
            }
            it = terminate_entry(it, coreio::error::status_thread_terminating);
        }
    }

  private:
    struct pending_request
    {
        coreio::io_msg message;
        pending_kind kind{};
        bool raw_line{};
    };

    [[nodiscard]] static bool terminates(pending_kind kind, bool raw_line,
                                         consoleapi::read_termination reason) noexcept
    {
        switch (reason)
        {
        case consoleapi::read_termination::none:
            return false;
        case consoleapi::read_termination::ctrl_c:
            return kind == pending_kind::console_read || (kind == pending_kind::raw && raw_line);
        case consoleapi::read_termination::ctrl_break:
            return kind != pending_kind::console_input;
        case consoleapi::read_termination::handle_closing:
        case consoleapi::read_termination::thread_dying:
            return true;
        }
        std::unreachable();
    }

    [[nodiscard]] static consoleapi::pending_read_kind to_api_kind(pending_kind kind) noexcept
    {
        switch (kind)
        {
        case pending_kind::console_read:
            return consoleapi::pending_read_kind::console_read;
        case pending_kind::console_read_unbuffered:
            return consoleapi::pending_read_kind::console_read_unbuffered;
        case pending_kind::console_input:
            return consoleapi::pending_read_kind::console_input;
        case pending_kind::raw:
            break;
        }
        std::unreachable();
    }

    [[nodiscard]] static pending_kind from_api_kind(consoleapi::pending_read_kind kind) noexcept
    {
        switch (kind)
        {
        case consoleapi::pending_read_kind::console_read:
            return pending_kind::console_read;
        case consoleapi::pending_read_kind::console_read_unbuffered:
            return pending_kind::console_read_unbuffered;
        case consoleapi::pending_read_kind::console_input:
            return pending_kind::console_input;
        case consoleapi::pending_read_kind::none:
            break;
        }
        std::unreachable();
    }

    std::list<pending_request>::iterator terminate_entry(std::list<pending_request>::iterator it, LONG status)
    {
        if (it->kind == pending_kind::raw)
        {
            ingress_.terminate_raw(it->message, status);
        }
        else
        {
            ingress_.terminate_api(it->message, to_api_kind(it->kind), status);
        }
        finish(it->message);
        return pending_.erase(it);
    }

    void flush_output(coreio::io_msg &message)
    {
        ingress_.flush_output(message);
    }

    void finish(coreio::io_msg &message)
    {
        completion_(message);
    }

    ingress_type &ingress_;
    frame_completion_sink completion_;
    std::list<pending_request> pending_;
};

} // namespace corehost::consolehost

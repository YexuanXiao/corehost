#pragma once

#include "console_server_ingress.hpp"

#include "win32/handle.hpp"

#include <Windows.h>

namespace corehost::conpty
{

// 处理一帧；处理不了（RAW_READ / ReadConsoleInput 等要挂起）就记下它，
// 等输入就绪后由 complete_pending 补完。
template <typename Connection = coreio::server_connection>
class console_server_frame_pump
{
  public:
    using ingress_type = console_server_ingress<Connection>;

    explicit console_server_frame_pump(ingress_type &ingress) noexcept : ingress_{ingress}
    {
    }

    console_server_frame_pump(const console_server_frame_pump &) = delete;
    console_server_frame_pump &operator=(const console_server_frame_pump &) = delete;

    void handle(coreio::io_msg &message, win32::handle_view completion)
    {
        if (ingress_.handle(message))
        {
            complete(completion);
            return;
        }

        pending_message_ = &message;
        pending_completion_ = completion;
        pending_api_ = ingress_.pending_api();
    }

    [[nodiscard]] bool complete_pending()
    {
        if (!pending_message_)
        {
            return false;
        }

        if (pending_api_)
        {
            if (!ingress_.handle(*pending_message_))
            {
                return false;
            }
        }
        else if (!ingress_.complete_pending())
        {
            return false;
        }

        pending_message_ = nullptr;
        pending_api_ = false;
        complete(pending_completion_);
        pending_completion_ = {};
        return true;
    }

    [[nodiscard]] bool pending() const noexcept
    {
        return pending_message_ != nullptr;
    }
    [[nodiscard]] bool cancel_pending_api()
    {
        if (!pending_message_ || !pending_api_)
        {
            return false;
        }
        if (!ingress_.cancel_api(*pending_message_))
        {
            return false;
        }
        pending_message_ = nullptr;
        pending_api_ = false;
        complete(pending_completion_);
        pending_completion_ = {};
        return true;
    }

  private:
    static void complete(win32::handle_view completion) noexcept
    {
        assert(completion.valid());
        (void)::SetEvent(completion.get());
    }

    ingress_type &ingress_;
    coreio::io_msg *pending_message_{};
    bool pending_api_{};
    win32::handle_view pending_completion_{};
};

} // namespace corehost::conpty

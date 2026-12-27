#pragma once

#include "libconsolehost/console_session.hpp"
#include "libconsole/console_context.hpp"
#include "libconsole/console_shared_state.hpp"
#include "libconsolehost/console_connect.hpp"
#include "libcoreio/input_payload.hpp"
#include "libcoreio/console_ctrl.hpp"
#include "defterm/null_carrier.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/wait.hpp"

#include <Windows.h>

#include <cstddef>
#include <cstdio>
#include <utility>
#include <vector>

namespace corehost::defterm
{

// Console-only defterm composition. It has no vt_in/vt_out/signal pipe and no
// terminal writer; clients read the kernel screen directly through the server.
template <typename Transport>
class defterm_app
{
  public:
    defterm_app(Transport &transport, coreio::process_registry &processes, win32::handle_view server,
                coreio::io_msg *initial_connect, interop::cell_extent size, config::text_measurement text_measurement,
                bool ambiguous_is_wide, win32::handle_view input_event)
        : payload_{server}, objects_{}, window_endpoint_{},
          // DefTerm has no explicit initial size and inherits the same
          // viewport-sized buffer behavior as ConPTY.
          context_{
              size, input_event, {}, text_measurement, ambiguous_is_wide, console::console_state::default_output_mode,
              0},
          api_{context_.screen(), context_.state(), context_.input(), objects_,
               window_endpoint_,  processes,        payload_,         console::host_console_surface{}},
          session_{transport, coreio::server_connection{server}, server, context_, api_, processes, objects_, *this},
          carrier_{server}, server_handle_{server}
    {
        if (initial_connect != nullptr)
        {
            consolehost::apply_connect_sequence(session_.connection(), *initial_connect, context_, server_handle_);
        }
    }

    defterm_app(const defterm_app &) = delete;
    defterm_app &operator=(const defterm_app &) = delete;

    class shutdown_guard
    {
      public:
        explicit shutdown_guard(defterm_app &app) noexcept : app_{app}
        {
        }

        shutdown_guard(const shutdown_guard &) = delete;
        shutdown_guard &operator=(const shutdown_guard &) = delete;

        ~shutdown_guard()
        {
            app_.shutdown();
        }

      private:
        defterm_app &app_;
    };

    void request_stop() noexcept
    {
        stop_event_.set();
        session_.request_stop();
    }

    void run()
    {
        shutdown_guard guard{*this};
        LOG2("defterm app run start");
        carrier_.start();
        LOG2("defterm window started");
        window_endpoint_.hwnd = reinterpret_cast<std::uintptr_t>(carrier_.handle());
        session_.start();
        LOG2("defterm server started");

        const auto result = win32::wait_any(stop_event_, session_.stopped_event(), carrier_.closed_event(), INFINITE);
        assert(result.signaled());
    }

    // 由 ConDrv 读线程直接调用：持锁处理这一帧。defterm 不产生终端输出。
    [[nodiscard]] coreio::request_state handle(coreio::io_msg &message)
    {
        coreio::request_state state{};
        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            state = session_.handle_frame(message);
            if (!context_.input().empty())
            {
                session_.complete_pending();
            }
            carrier_.publish(context_.take_output());
            session_.finish_control_events(console_lock, delivery_);
        }
        return state;
    }

  private:
    void shutdown() noexcept
    {
        session_.stop_and_join();
        carrier_.stop_and_join();
    }

    // 必须先于 context_/api_ 声明：它们持有它的引用，且它的析构要晚于它们。
    coreio::input_payload_reader payload_;
    coreio::condrv_objects objects_;
    coreio::window_endpoint window_endpoint_;
    console::console_shared_state shared_;
    console::console_context context_;
    // API 服务由 app 装配（C1 第 2 步）。
    consoleapi::host_console_api api_;
    consolehost::host_console_session<Transport, coreio::server_connection, defterm_app> session_;
    null_carrier carrier_;
    coreio::ctrl_delivery delivery_;
    win32::handle_view server_handle_;
    win32::event stop_event_{win32::create_tag, true, false};
};

} // namespace corehost::defterm

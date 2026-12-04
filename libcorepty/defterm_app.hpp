#pragma once

#include "condrv_server_source.hpp"
#include "console_connection_ingress.hpp"
#include "console_kernel.hpp"
#include "defterm_connect.hpp"
#include "input_payload.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"
#include "console_server_frame_pump.hpp"
#include "console_server_ingress.hpp"
#include "pseudo_window_source.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"

#include <Windows.h>

#include <cstddef>
#include <cstdio>

namespace corehost::conpty
{

// Console-only defterm composition. It has no vt_in/vt_out/signal pipe and no
// terminal writer; clients read the kernel screen directly through the server.
template <typename Transport>
class defterm_app
{
  public:
    defterm_app(Transport &transport, win32::handle_view server, coreio::io_msg *initial_connect, short width,
                short height, config::text_measurement text_measurement, bool ambiguous_is_wide,
                win32::handle_view input_event)
        : transport_{transport}, payload_{server},
          kernel_{static_cast<std::size_t>(width), static_cast<std::size_t>(height), payload_, input_event},
          kernel_ingress_{kernel_, text_measurement, ambiguous_is_wide}, connection_{server, kernel_}, raw_{kernel_},
          server_ingress_{connection_, kernel_ingress_, raw_, server}, window_{server}, server_{transport_},
          pump_{server_ingress_}, server_handle_{server}
    {
        kernel_.state().output_mode = 0x0001 | 0x0002 | 0x0004;
        server_.set_handler(*this);

        if (initial_connect != nullptr)
        {
            // CONNECT 携带客户端要求的缓冲区尺寸与标题，先写进控制台状态
            // 再处理连接，否则客户端第一次查询看到的是默认状态。
            apply_connect_info(*initial_connect, kernel_);
        }
        if (initial_connect != nullptr && connection_.handle(*initial_connect))
        {
            coreio::complete_io(server_handle_, initial_connect->complete);
        }
    }

    defterm_app(const defterm_app &) = delete;
    defterm_app &operator=(const defterm_app &) = delete;

    ~defterm_app()
    {
        stop_components();
    }

    void request_stop() noexcept
    {
        (void)::SetEvent(stop_.get());
        transport_.stop();
    }

    void run()
    {
        LOG2("defterm app run start");
        window_.start();
        LOG2("defterm window started");
        kernel_.api().set_window_handle(reinterpret_cast<std::uintptr_t>(window_.handle()));
        server_.start();
        LOG2("defterm server started");

        const HANDLE waits[] = {
            stop_.get(),
            server_.stopped_event().get(),
            window_.close_requested().get(),
        };

        for (;;)
        {
            const auto wait = ::WaitForMultipleObjects(3, waits, FALSE, INFINITE);
            if (wait == WAIT_OBJECT_0 || wait == WAIT_OBJECT_0 + 1 || wait == WAIT_OBJECT_0 + 2)
            {
                break;
            }
            win32::throw_last_error();
        }
        stop_components();
    }

    // 由 ConDrv 读线程直接调用：持锁处理这一帧。defterm 不产生终端输出。
    [[nodiscard]] bool handle(coreio::io_msg &message, win32::handle_view completion)
    {
        std::unique_lock<win32::srwlock> console_lock{kernel_.lock()};
        pump_.handle(message, completion);
        if (!kernel_.input().empty())
        {
            (void)pump_.complete_pending();
        }
        (void)kernel_.take_output();
        return true;
    }

  private:
    void stop_components() noexcept
    {
        if (stopped_)
        {
            return;
        }
        stopped_ = true;
        transport_.stop();
        server_.stop_and_join();
        window_.stop_and_join();
    }

    Transport &transport_;
    // 必须先于 kernel_ 声明：console_api 持有它的引用，且它的析构要晚于 kernel_。
    coreio::input_payload_reader payload_;
    console::console_kernel kernel_;
    console::console_kernel_ingress kernel_ingress_;
    console_connection_ingress<> connection_;
    console_raw_ingress raw_;
    console_server_ingress<> server_ingress_;
    conptyio::pseudo_window_source window_;
    coreio::condrv_server_source<Transport, defterm_app> server_;
    console_server_frame_pump<> pump_;
    win32::handle_view server_handle_;
    win32::event stop_{win32::create_tag, true, false};
    bool stopped_{};
};

} // namespace corehost::conpty

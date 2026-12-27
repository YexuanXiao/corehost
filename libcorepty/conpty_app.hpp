#pragma once

#include "libconsolehost/console_session.hpp"
#include "conpty_console_surface.hpp"
#include "libconsole/console_context.hpp"
#include "libconsole/console_shared_state.hpp"
#include "libcoreio/input_payload.hpp"
#include "libcoreio/console_ctrl.hpp"
#include "pty_input_source.hpp"
#include "pty_signal_source.hpp"
#include "libpseudowindow/pseudo_window_source.hpp"
#include "pipe_carrier.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/wait.hpp"
#include "win32/thread.hpp"

#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace corehost::conpty
{

// Standalone ConPTY composition. It owns the new sources, kernel, ingress and
// terminal sink; it does not use corepty::session or session_loop.
template <typename Transport, typename Connection>
class conpty_app
{
  public:
    conpty_app(Transport &transport, coreio::process_registry &processes, Connection connection,
               win32::handle_view vt_in, win32::handle_view vt_out, win32::handle_view signal,
               win32::handle_view input_event, interop::cell_extent size, config::text_measurement text_measurement,
               bool ambiguous_is_wide, bool inherit_cursor = false)
        : processes_{processes}, payload_{connection.server}, objects_{}, window_endpoint_{}, shared_{},
          // ConPTY starts with the screen buffer height equal to the viewport;
          // the terminal owns scrollback, so conhost keeps no extra rows.
          context_{
              size, input_event, {}, text_measurement, ambiguous_is_wide, console::console_state::terminal_output_mode,
              0},
          window_{connection.server}, input_{vt_in, *this}, signal_{signal, *this},
          stop_event_{win32::create_tag, true, false}, carrier_{vt_out, inherit_cursor, context_, true},
          api_{context_.screen(), context_.state(), context_.input(), objects_,
               window_endpoint_,  processes,        payload_,         conpty_console_surface{carrier_}},
          session_{transport, std::move(connection), connection.server, context_, api_, processes, objects_, *this}
    {
        LOG2("conpty handles in=%p out=%p type_in=%u type_out=%u", reinterpret_cast<void *>(vt_in.get()),
             reinterpret_cast<void *>(vt_out.get()), ::GetFileType(vt_in.get()), ::GetFileType(vt_out.get()));
    }

    conpty_app(const conpty_app &) = delete;
    conpty_app &operator=(const conpty_app &) = delete;

    void request_stop() noexcept
    {
        stop_event_.set();
        session_.request_stop();
    }

    void run()
    {
        stop_guard guard{*this};
        input_.start();
        // window 必须先于 signal：ShowHideWindow 需要在窗口创建后立即生效，
        // 否则启动早期的 show/hide 会在 hwnd_ 为空时被丢弃。
        window_.start();
        window_endpoint_.hwnd = reinterpret_cast<std::uintptr_t>(window_.handle());
        signal_.start();
        session_.start();

        // 输入、信号、ConDrv 都由各自读线程持锁直写。主循环只处理关闭信号
        // 和 pseudo window 的 visibility 事件；输出由 carrier 的输出 worker 写。
        for (;;)
        {
            const auto result = win32::wait_any(stop_event_, window_.close_requested_event(), session_.stopped_event(),
                                                carrier_.closed_event(), window_.visibility_event(), INFINITE);
            assert(result.signaled());
            if (result.index == 4)
            {
                std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
                carrier_.flush_pending_output();
                carrier_.write_window_visibility(window_.visible());
                continue;
            }
            switch (result.index)
            {
            case 0:
            case 2:
                break;
            case 1:
                window_close_ = true;
                break;
            case 3:
                terminal_close_ = true;
                break;
            default:
                std::unreachable();
            }
            break;
        }
        LOG("conpty main loop exit window_close=%d terminal_close=%d", window_close_ ? 1 : 0, terminal_close_ ? 1 : 0);

        // 退出前必须往输出管道写一次模式关闭序列，把启动时开的 Focus Event
        // Mode 和 Win32 Input Mode 关掉。不关闭的话，客户端会停在这些模式下读输入，
        // 而宿主已经开始销毁控制台；PSReadLine 的后台 ReadKey 可能在
        // System.Console.ReadKey 里得到无效操作。
        //
        // 三种退出原因都意味着"终端没了"：窗口主动要求关闭、输出管道断开、
        // 以及 vt_in 读到 EOF（on_input_eof 置的 stop_event_）。后两者都不会
        // 置 window_close_/terminal_close_，所以这里不能只看那两个标志。
        LOG("conpty sending 1004l/9001l before teardown");
        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            carrier_.write_private_mode(console::private_mode::focus_events, false);
            carrier_.write_private_mode(console::private_mode::win32_input, false);
        }
        if (!win32::wait_one(stop_event_, 0).signaled())
        {
            carrier_.wait_enqueued_output();
        }

        // CTRL_CLOSE 不在退出主路径投递，而是在 vt_in 读到 EOF 的清理里发。
    }

    // 由 ConDrv 读线程直接调用：持锁处理并提交这一帧的输出。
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
            carrier_.flush_pending_output();
            session_.finish_control_events(console_lock, delivery_);
        }
        return state;
    }

  private:
    friend class conptyio::pty_input_source<conpty_app>;
    friend class conptyio::pty_signal_source<conpty_app>;

    void on_input_bytes(std::span<const char16_t> text)
    {
        std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
        session_.kernel_ingress().feed_input(std::u16string_view{text.data(), text.size()});
        // Text parsed before a control key is offered to the normal head;
        // the termination then applies to whatever remains.
        session_.complete_pending();
        carrier_.flush_pending_output();
        session_.finish_control_events(console_lock, delivery_);
    }

    void on_input_eof()
    {
        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            (void)session_.kernel_ingress().close_input_handle(0);
            // The VT input pipe has no conhost read-termination event. The
            // terminal closing its input is the same observable input stop as
            // an input handle closing, so pending reads complete with
            // STATUS_ALERTED through the normal handle_closing path.
            session_.terminate_input(consoleapi::read_termination::handle_closing);
            carrier_.flush_pending_output();
        }

        // vt_in 读到 EOF 说明终端已经关掉了它的输入管道——用户关窗口就是这个时刻。
        // 主循环只等 ConDrv 断开或输出写失败，而交互式会话里二者都不会发生
        // （cmd 还在跑、也没有输出要写），进程于是会一直挂着。这里直接置位 stop_event_，
        // 让主循环立刻退出。
        LOG("conpty vt_in EOF; stopping main loop");
        stop_event_.set();

        // 通知客户端控制台关闭。这一句必须跑在**输入读线程**的退出清理里，不在进程
        // 退出的主路径上。user32!ConsoleControl(ConsoleEndTask) 会等目标客户端处理完
        // （实测对 PowerShell 整整 5 秒）；放在主路径上会把这 5 秒变成"关闭终端后
        // corehost 残留"，放在这里则主循环同时退出，进程不必等它。进程 ID 在控制台
        // 锁内快照，锁外投递，避免 ConsoleControl 阻塞控制台线程。
        std::vector<std::int32_t> ctrl_targets;
        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            const auto processes = processes_.processes();
            ctrl_targets.assign(processes.begin(), processes.end());
        }
        delivery_.deliver_to_processes(std::span<const std::int32_t>{ctrl_targets}, CTRL_CLOSE_EVENT);
    }

    void on_signal(std::uint16_t id, std::span<const std::byte> payload)
    {
        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            // Only a resize that actually turned into a window-buffer-size
            // input record can satisfy a waiting read.
            if (apply_signal(id, payload))
            {
                session_.complete_pending();
            }
            carrier_.flush_pending_output();
        }
    }

    void on_signal_eof()
    {
        on_input_eof();
    }

    bool apply_signal(std::uint16_t id, std::span<const std::byte> payload)
    {
        switch (static_cast<conptyio::pty_signal>(id))
        {
        case conptyio::pty_signal::resize_window: {
            std::uint32_t packed = 0;
            std::memcpy(&packed, payload.data(), sizeof(packed));
            return session_.kernel_ingress().apply_resize(static_cast<std::uint16_t>(packed & 0xFFFFu),
                                                          static_cast<std::uint16_t>(packed >> 16));
        }
        case conptyio::pty_signal::clear_buffer: {
            std::uint16_t keep_cursor_row = 0;
            std::memcpy(&keep_cursor_row, payload.data(), sizeof(keep_cursor_row));
            session_.kernel_ingress().clear(keep_cursor_row != 0);
            break;
        }
        case conptyio::pty_signal::show_hide_window: {
            std::uint16_t visible = 0;
            std::memcpy(&visible, payload.data(), sizeof(visible));
            window_.show(visible != 0);
            break;
        }
        case conptyio::pty_signal::set_parent: {
            std::uint64_t parent = 0;
            std::memcpy(&parent, payload.data(), sizeof(parent));
            window_.set_parent(reinterpret_cast<HWND>(parent));
            break;
        }
        default:
            break;
        }
        return false;
    }

    struct stop_guard
    {
        conpty_app &app;
        ~stop_guard()
        {
            app.shutdown();
        }
    };

    void shutdown() noexcept
    {
        session_.stop_and_join();
        input_.stop_and_join();
        signal_.stop_and_join();
        window_.stop_and_join();
        carrier_.stop_and_join();
    }

    // 入口拥有的进程表：app 的 Ctrl 投递、api 与 session 都只用它的引用。
    coreio::process_registry &processes_;
    // 必须先于 context_/api_ 声明：它们持有它的引用，且它的析构要晚于它们。
    coreio::input_payload_reader payload_;
    coreio::condrv_objects objects_;
    coreio::window_endpoint window_endpoint_;
    console::console_shared_state shared_;
    console::console_context context_;
    conptyio::pseudo_window_source window_;
    conptyio::pty_input_source<conpty_app> input_;
    conptyio::pty_signal_source<conpty_app> signal_;
    win32::event stop_event_;
    // carrier_ 必须先于 api_ 构造：API 持有的 Surface 引用它。
    pipe_carrier carrier_;
    consoleapi::console_api<conpty_console_surface> api_;
    consolehost::console_session<Transport, Connection, conpty_app, conpty_console_surface> session_;
    coreio::ctrl_delivery delivery_;
    bool window_close_{};
    bool terminal_close_{};
};

} // namespace corehost::conpty

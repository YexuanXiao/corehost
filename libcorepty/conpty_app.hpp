#pragma once

#include "condrv_server_source.hpp"
#include "console_connection_ingress.hpp"
#include "console_kernel.hpp"
#include "input_payload.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"
#include "console_server_frame_pump.hpp"
#include "console_server_ingress.hpp"
#include "console_ctrl.hpp"
#include "pty_input_source.hpp"
#include "pty_signal_source.hpp"
#include "pseudo_window_source.hpp"
#include "terminal_sink.hpp"
#include "terminal_writer.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/thread.hpp"

#include <Windows.h>

#include <cstddef>

namespace corehost::conpty
{

// Standalone ConPTY composition. It owns the new sources, kernel, ingress and
// terminal sink; it does not use corepty::session or session_loop.
template <typename Transport, typename Connection = coreio::server_connection>
class conpty_app
{
  public:
    conpty_app(Transport &transport, Connection connection, win32::handle_view vt_in, win32::handle_view vt_out,
               win32::handle_view signal, win32::handle_view input_event, short width, short height,
               config::text_measurement text_measurement, bool ambiguous_is_wide, unsigned long attached_process_id = 0,
               bool inherit_cursor = false)
        : transport_{transport}, payload_{connection.server},
          kernel_{static_cast<std::size_t>(width), static_cast<std::size_t>(height), payload_, input_event},
          kernel_ingress_{kernel_, text_measurement, ambiguous_is_wide}, connection_{connection, kernel_},
          raw_{kernel_}, server_ingress_{connection_, kernel_ingress_, raw_, connection.server},
          window_{connection.server}, input_{vt_in}, signal_{signal}, writer_{vt_out}, sink_{writer_},
          server_{transport_}, pump_{server_ingress_}, stop_{win32::create_tag, true, false}
    {
        kernel_.state().output_mode = 0x0001 | 0x0002 | 0x0004;
        server_.set_handler(*this);
        // 读线程持有本对象的指针：必须在 start() 之前装好 sink。
        input_.set_sink(*this);
        signal_.set_sink(*this);
        LOG2("conpty handles in=%p out=%p type_in=%u type_out=%u", reinterpret_cast<void *>(vt_in.get()),
             reinterpret_cast<void *>(vt_out.get()), ::GetFileType(vt_in.get()), ::GetFileType(vt_out.get()));
        if (attached_process_id != 0)
        {
            kernel_.processes().add(attached_process_id);
        }

        vtserializer::append_clear_screen(writer_.buffer());
        vtserializer::append_cup(writer_.buffer(), 0, 0);
        writer_.buffer().append_text(u8"\x1b[?9001h");
        if (inherit_cursor)
        {
            vtserializer::append_request_cursor_position(writer_.buffer());
        }
        writer_.flush();
    }

    conpty_app(const conpty_app &) = delete;
    conpty_app &operator=(const conpty_app &) = delete;

    ~conpty_app()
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
        input_.start();
        signal_.start();
        window_.start();
        kernel_.api().set_window_handle(reinterpret_cast<std::uintptr_t>(window_.handle()));
        server_.start();

        // 输入、信号、ConDrv 都由各自读线程持锁直写，主循环只处理关闭信号。
        const HANDLE waits[] = {
            stop_.get(),
            window_.close_requested().get(),
            server_.stopped_event().get(),
            sink_.closed_event().get(),
        };

        for (;;)
        {
            const auto wait = ::WaitForMultipleObjects(4, waits, FALSE, INFINITE);
            if (wait == WAIT_OBJECT_0 + 2 || wait == WAIT_OBJECT_0)
            {
                break;
            }
            if (wait == WAIT_OBJECT_0 + 1)
            {
                window_close_ = true;
                break;
            }
            if (wait == WAIT_OBJECT_0 + 3)
            {
                terminal_close_ = true;
                break;
            }
            win32::throw_last_error();
        }
        LOG("conpty main loop exit window_close=%d terminal_close=%d", window_close_ ? 1 : 0, terminal_close_ ? 1 : 0);

        // 退出前必须往输出管道写一次模式关闭序列，把启动时开的 Focus Event
        // Mode 和 Win32 Input Mode 关掉。
        //
        // 启动时我们发了 "\x1b[?9001h" 打开 Win32 Input Mode（构造函数里），
        // 但退出时从不发送对应的关闭序列。客户端于是仍处在这个模式下去读输入，
        // 而宿主已经开始销毁控制台——PSReadLine 的后台 ReadKey 因此在
        // System.Console.ReadKey 里抛未捕获的 InvalidOperationException：
        //   WER Fault bucket 1326533859606945315, type 5
        //   P6: System.Console.ReadKey   P7: PSRead..adKey Thread
        // cmd.exe 不用后台 ReadKey，所以不受影响，与实测一致。
        //
        // 三种退出原因都意味着"终端没了"：窗口主动要求关闭、输出管道断开、
        // 以及 vt_in 读到 EOF（on_input_eof 置的 stop_）。后两者都不会
        // 置 window_close_/terminal_close_，所以这里不能只看那两个标志。
        LOG("conpty sending 9001l/1004l before teardown");
        writer_.buffer().append_text(u8"\x1b[?1004l\x1b[?9001l");
        // flush 必须在这里同步完成：之后 stop_components() 会停掉 writer。
        writer_.flush();

        // CTRL_CLOSE 不在退出主路径投递，而是在 vt_in 读到 EOF 的清理里发。
        stop_components();
    }

    // 由 ConDrv 读线程直接调用：持锁处理这一帧，锁外提交输出。
    [[nodiscard]] bool handle(coreio::io_msg &message, win32::handle_view completion)
    {
        conptyio::terminal_sink::batch bytes;
        {
            std::unique_lock<win32::srwlock> console_lock{kernel_.lock()};
            pump_.handle(message, completion);
            if (!kernel_.input().empty())
            {
                (void)pump_.complete_pending();
            }
            bytes = compose_output();
        }
        submit_output(sink_, std::move(bytes));
        return true;
    }

  private:
    friend class conptyio::pty_input_source<conpty_app>;
    friend class conptyio::pty_signal_source<conpty_app>;

    void on_input_bytes(std::span<const char16_t> text)
    {
        conptyio::terminal_sink::batch bytes;
        {
            std::unique_lock<win32::srwlock> console_lock{kernel_.lock()};
            kernel_ingress_.feed_input(std::u16string_view{text.data(), text.size()});
            (void)pump_.complete_pending();
            bytes = compose_output();
        }
        submit_output(sink_, std::move(bytes));
    }

    void on_input_eof()
    {
        conptyio::terminal_sink::batch bytes;
        {
            std::unique_lock<win32::srwlock> console_lock{kernel_.lock()};
            raw_.on_input_eof();
            (void)pump_.complete_pending();
            bytes = compose_output();
        }
        submit_output(sink_, std::move(bytes));

        // vt_in 读到 EOF 说明终端已经关掉了它的输入管道——用户关窗口就是这个时刻。
        // 主循环只等 ConDrv 断开或输出写失败，而交互式会话里二者都不会发生
        // （cmd 还在跑、也没有输出要写），进程于是会一直挂着。这里直接置位 stop_，
        // 让主循环立刻退出。
        LOG("conpty vt_in EOF; stopping main loop");
        (void)::SetEvent(stop_.get());

        // 通知客户端控制台关闭。这一句必须跑在**输入读线程**的退出清理里，不在进程
        // 退出的主路径上。user32!ConsoleControl(ConsoleEndTask) 会等目标客户端处理完
        // （实测对 PowerShell 整整 5 秒）；放在主路径上会把这 5 秒变成"关闭终端后
        // corehost 残留"，放在这里则主循环同时退出，进程不必等它。
        delivery_.deliver_to_all(kernel_.processes(), CTRL_CLOSE_EVENT);
    }

    void on_signal(std::uint16_t id, std::span<const std::byte> payload)
    {
        conptyio::terminal_sink::batch bytes;
        {
            std::unique_lock<win32::srwlock> console_lock{kernel_.lock()};
            apply_signal(id, payload);
            (void)pump_.complete_pending();
            bytes = compose_output();
        }
        submit_output(sink_, std::move(bytes));
    }

    void on_signal_eof()
    {
        on_input_eof();
    }

    // 必须在持有 kernel_.lock() 时调用：只生成字节，不触碰 sink 的队列。
    // 返回空 batch 表示本帧没有变化。
    [[nodiscard]] conptyio::terminal_sink::batch compose_output()
    {
        const auto output = kernel_.take_output();
        if (!console::output_changed(output))
        {
            return {};
        }
        return sink_.compose(output);
    }

    // 必须在**释放** kernel_.lock() 之后调用：这里可能阻塞等待队列空间。
    static void submit_output(conptyio::terminal_sink &sink, conptyio::terminal_sink::batch &&bytes)
    {
        sink.submit(std::move(bytes));
    }

    void apply_signal(std::uint16_t id, std::span<const std::byte> payload)
    {
        switch (static_cast<conptyio::pty_signal>(id))
        {
        case conptyio::pty_signal::resize_window: {
            std::uint32_t packed = 0;
            std::memcpy(&packed, payload.data(), sizeof(packed));
            kernel_ingress_.apply_resize(static_cast<std::uint16_t>(packed & 0xFFFFu),
                                         static_cast<std::uint16_t>(packed >> 16));
            break;
        }
        case conptyio::pty_signal::clear_buffer:
            kernel_ingress_.clear();
            break;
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
    }

    void stop_components() noexcept
    {
        if (stopped_)
        {
            return;
        }
        stopped_ = true;
        transport_.stop();
        server_.stop_and_join();
        input_.stop_and_join();
        signal_.stop_and_join();
        window_.stop_and_join();
        sink_.stop_and_join();
    }

    Transport &transport_;
    // 必须先于 kernel_ 声明：console_api 持有它的引用，且它的析构要晚于 kernel_。
    coreio::input_payload_reader payload_;
    console::console_kernel kernel_;
    console::console_kernel_ingress kernel_ingress_;
    console_connection_ingress<Connection> connection_;
    console_raw_ingress raw_;
    console_server_ingress<Connection> server_ingress_;
    conptyio::pseudo_window_source window_;
    conptyio::pty_input_source<conpty_app> input_;
    conptyio::pty_signal_source<conpty_app> signal_;
    conptyio::terminal_writer writer_;
    conptyio::terminal_sink sink_;
    coreio::condrv_server_source<Transport, conpty_app> server_;
    console_server_frame_pump<Connection> pump_;
    win32::event stop_;
    coreio::ctrl_delivery delivery_;
    bool window_close_{};
    bool terminal_close_{};
    bool stopped_{};
};

} // namespace corehost::conpty

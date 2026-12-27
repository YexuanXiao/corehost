#pragma once

// ConDrv 通路（L2）：连接、原始字节路由、服务帧泵与服务器源。
// 三个 app 原先各自声明并拼装同样的 6 个成员；这里收拢成一份，
// app 只保留 kernel / 窗口 / 终端载体与自己的等待集合。
//
// 通的响应仍直接投递给 app（Receiver），session 只做通路装配，
// 因此不引入回调或运行期分派。

#include "libcoreio/condrv_io.hpp"
#include "libcoreio/condrv_server_source.hpp"
#include "console_connection_ingress.hpp"
#include "libcoreio/condrv_objects.hpp"
#include "libconsole/console_api.hpp"
#include "libconsole/console_context.hpp"
#include "libcoreio/process_registry.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"
#include "console_server_frame_pump.hpp"
#include "console_server_ingress.hpp"

#include "win32/srwlock.hpp"

#include <cassert>
#include <mutex>
#include <utility>
#include <vector>

namespace corehost::consolehost
{

template <typename Transport, typename Connection, typename Receiver, typename Surface>
class console_session
{
  public:
    console_session(Transport &transport, Connection connection, win32::handle_view server,
                    console::console_context &context, consoleapi::console_api<Surface> &api,
                    coreio::process_registry &processes, coreio::condrv_objects &objects, Receiver &receiver)
        : api_{api}, kernel_ingress_{context, api}, connection_{std::move(connection), processes, objects},
          raw_{context}, server_ingress_{connection_, kernel_ingress_, raw_, server},
          pump_{server_ingress_, frame_completion_sink{server, &submit_frame_completion}}, server_{transport, receiver}
    {
    }

    console_session(const console_session &) = delete;
    console_session &operator=(const console_session &) = delete;

    void start()
    {
        server_.start();
    }

    void request_stop() noexcept
    {
        server_.request_stop();
    }

    // Stop and join the ConDrv source. This is the CoreHost equivalent of
    // conhost's console-IO-thread shutdown: pending requests are not drained
    // here. Normally they are completed by process/handle/input termination
    // events while the connection is alive; at hard server shutdown conhost's
    // IO thread exits without completing the remaining waiters, and the
    // transport disconnect is the observable termination.
    void stop_and_join() noexcept
    {
        server_.stop_and_join();
    }

    [[nodiscard]] win32::handle_view stopped_event() const noexcept
    {
        return server_.stopped_event();
    }

    // 调用方必须已持有控制台锁。
    [[nodiscard]] coreio::request_state handle_frame(coreio::io_msg &message)
    {
        return pump_.handle(message);
    }

    // 显式控制台事务收尾：调用方按普通方式持有 std::unique_lock。本函数在
    // 锁内收集控制位和读终止，应用读终止；有控制事件时短暂解锁交付，再重新
    // 加锁。不使用 lock guard 对象、回调或函数指针。
    template <typename ControlRoute>
    void finish_control_events(std::unique_lock<win32::srwlock> &console_lock, ControlRoute &route)
    {
        assert(console_lock.owns_lock());
        auto events = api_.collect_ctrl_events();
        const auto termination = api_.take_input_termination();
        if (termination != consoleapi::read_termination::none)
        {
            terminate_input(termination);
        }
        if (events.empty())
        {
            return;
        }
        console_lock.unlock();
        for (const auto &[event, process] : events)
        {
            route.deliver(process, event);
        }
        console_lock.lock();
        assert(console_lock.owns_lock());
    }

    void complete_pending()
    {
        pump_.complete_pending();
    }

    void terminate_input(consoleapi::read_termination reason)
    {
        pump_.terminate_input(reason);
    }

    [[nodiscard]] console_connection_ingress<Connection> &connection() noexcept
    {
        return connection_;
    }

    [[nodiscard]] console::console_kernel_ingress<Surface> &kernel_ingress() noexcept
    {
        return kernel_ingress_;
    }

    [[nodiscard]] console_raw_ingress &raw() noexcept
    {
        return raw_;
    }

  private:
    consoleapi::console_api<Surface> &api_;
    console::console_kernel_ingress<Surface> kernel_ingress_;
    console_connection_ingress<Connection> connection_;
    console_raw_ingress raw_;
    console_server_ingress<Connection, Surface> server_ingress_;
    console_server_frame_pump<Connection, Surface> pump_;
    coreio::condrv_server_source<Transport, Receiver> server_;
};

template <typename Transport, typename Connection, typename Receiver>
using host_console_session = console_session<Transport, Connection, Receiver, console::host_console_surface>;

} // namespace corehost::consolehost

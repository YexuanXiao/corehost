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

namespace corehost::conpty
{

template <typename Transport, typename Connection, typename Receiver, typename Surface>
class console_session
{
  public:
    console_session(Transport &transport, Connection connection, win32::handle_view server,
                    console::console_context &context, consoleapi::console_api<Surface> &api,
                    coreio::process_registry &processes, coreio::condrv_objects &objects, Receiver &receiver)
        : kernel_ingress_{context, api}, connection_{std::move(connection), processes, objects},
          raw_{context}, server_ingress_{connection_, kernel_ingress_, raw_, server}, pump_{server_ingress_},
          server_{transport, receiver}
    {
    }

    console_session(const console_session &) = delete;
    console_session &operator=(const console_session &) = delete;

    void start()
    {
        server_.start();
    }

    void stop_and_join() noexcept
    {
        server_.stop_and_join();
    }

    [[nodiscard]] win32::handle_view stopped_event() const noexcept
    {
        return server_.stopped_event();
    }

    // 调用方必须已持有控制台锁。
    void handle_frame(coreio::io_msg &message, win32::handle_view completion)
    {
        pump_.handle(message, completion);
    }

    void complete_pending()
    {
        pump_.complete_pending();
    }

    void cancel_pending_api()
    {
        pump_.cancel_pending_api();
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
    console::console_kernel_ingress<Surface> kernel_ingress_;
    console_connection_ingress<Connection> connection_;
    console_raw_ingress raw_;
    console_server_ingress<Connection, Surface> server_ingress_;
    console_server_frame_pump<Connection, Surface> pump_;
    coreio::condrv_server_source<Transport, Receiver> server_;
};

template <typename Transport, typename Connection, typename Receiver>
using host_console_session = console_session<Transport, Connection, Receiver, console::host_console_surface>;

} // namespace corehost::conpty

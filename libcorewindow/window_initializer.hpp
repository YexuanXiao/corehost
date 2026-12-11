#pragma once

// 窗口 app 的"首连接"策略。两种流程用两种类型表达，不在运行期判断：
//   - no_connect_initializer     flow 7（宿主自建控制台并拉起客户端）
//   - connect_initializer        flow 3/5（接管已协商的会话，有首连接）
// 顺序固定：登记 → 应用 body → 分配句柄并完成（state_analysis.md 4.3）。

#include "libcoreio/condrv_io.hpp"
#include "libcorepty/console_connect.hpp"
#include "libconsole/console_context.hpp"
#include "libcoreio/console_server_msg.hpp"
#include "win32/handle.hpp"
#include "win32/string.hpp"

namespace corehost::window
{

// 已协商会话的初始窗口标题：CONNECT body 是唯一来源，缺失时为空的借用视图。
// 窗口在 client 退出后用它拼 "标题 (client exited: ...)"。
[[nodiscard]] inline win32::u16cstring_view connected_window_title(const coreio::io_msg &connect_message) noexcept
{
    const auto *info = coreio::server_info(connect_message);
    return info != nullptr ? coreio::server_title(*info) : win32::u16cstring_view{};
}

// 无首连接：控制台状态由构造参数决定，这里只把启动标题写入控制台。
struct no_connect_initializer
{
    win32::u16cstring_view title;

    template <typename Connection>
    void apply(Connection &, console::console_context &context, win32::handle_view) const
    {
        context.state().title.assign(title.data(), title.size());
        context.state().original_title.assign(title.data(), title.size());
    }
};

// 有首连接：与 defterm 共用同一份顺序实现。
struct connect_initializer
{
    coreio::io_msg &message;

    template <typename Connection>
    void apply(Connection &connection, console::console_context &context, win32::handle_view server) const
    {
        conpty::apply_connect_sequence(connection, message, context, server);
    }
};

} // namespace corehost::window

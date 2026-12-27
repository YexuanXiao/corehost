#pragma once

// 首连接的固定顺序：
//   登记进程 → 应用 CONNECT body → 写原始标题 → 分配句柄（准备完成） → 发送完成。
// 所有"接管已协商会话"的入口共用这一份实现，避免各 app 各写一遍。
//
// prepare_first_connect 只做前四步（可单独测试）；complete_first_connect 发送完成。
// apply_connect_sequence 是两者的组合，供 app 使用。

#include "libcoreio/condrv_io.hpp"
#include "libconsole/console_context.hpp"
#include "libcoreio/console_server_msg.hpp"
#include "win32/handle.hpp"

namespace corehost::consolehost
{

// defterm 的控制台由客户端通过 CONSOLE_IO_CONNECT 描述：缓冲区尺寸与窗口标题
// 都在 CONSOLE_SERVER_MSG 里。所有接管已协商会话的入口共用这一份实现。
inline void apply_connect_info(const coreio::io_msg &message, console::console_context &context)
{
    const auto *info = coreio::server_info(message);
    if (info == nullptr)
    {
        return;
    }

    const auto width = static_cast<std::size_t>(info->ScreenBufferSize.X);
    const auto height = static_cast<std::size_t>(info->ScreenBufferSize.Y);
    if (width != 0 && height != 0 && (width != context.screen().width() || height != context.screen().height()))
    {
        context.screen().resize(interop::to_cell_extent(width, height), context.state().default_style);
        context.state().resize(width, height);
    }

    const auto title = coreio::server_title(*info);
    const std::u16string_view current{context.state().title.data(), context.state().title.size()};
    if (!title.empty() && current != title)
    {
        context.state().title.assign(title.data(), title.size());
        context.state().output.title_changed = true;
    }
}

template <typename Connection>
void prepare_first_connect(Connection &connection, coreio::io_msg &message, console::console_context &context)
{
    connection.register_connect(message);
    apply_connect_info(message, context);
    if (const auto *info = coreio::server_info(message))
    {
        const auto title = coreio::server_title(*info);
        if (!title.empty())
        {
            context.state().original_title.assign(title.data(), title.size());
        }
    }
    connection.accept_connect(message);
}

inline void complete_first_connect(win32::handle_view server, coreio::io_msg &message)
{
    // CONNECT's completion failure is a dead-client path; the caller has already
    // published process/session state and cannot retry this message.
    coreio::complete_io(server, message.complete, coreio::completion_notification);
}

template <typename Connection>
void apply_connect_sequence(Connection &connection, coreio::io_msg &message, console::console_context &context,
                            win32::handle_view server)
{
    prepare_first_connect(connection, message, context);
    complete_first_connect(server, message);
}

} // namespace corehost::consolehost

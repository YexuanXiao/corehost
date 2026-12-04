#pragma once

#include "console_kernel.hpp"
#include "console_server_msg.hpp"

#include <Windows.h>

#include <cassert>
#include <cstddef>
#include <string_view>

namespace corehost::conpty
{

// defterm 的控制台由客户端通过 CONSOLE_IO_CONNECT 描述：缓冲区尺寸与窗口标题
// 都在 CONSOLE_SERVER_MSG 里。原实现（main 的 defterm console_session）在
// CONNECT 时把它们应用进控制台状态；切到 defterm_app 后这一步丢了，导致
// 控制台以默认/空状态启动。
inline void apply_connect_info(const coreio::io_msg &message, console::console_kernel &kernel)
{
    const auto *info = coreio::server_info(message);
    if (info == nullptr)
    {
        return;
    }

    const auto width = static_cast<std::size_t>(info->ScreenBufferSize.X);
    const auto height = static_cast<std::size_t>(info->ScreenBufferSize.Y);
    if (width != 0 && height != 0 && (width != kernel.screen().width() || height != kernel.screen().height()))
    {
        kernel.screen().resize(width, height, kernel.state().default_style);
        kernel.state().resize(width, height);
    }

    const auto title = coreio::server_title(*info);
    const std::u16string_view current{kernel.state().title.data(), kernel.state().title.size()};
    if (!title.empty() && current != title)
    {
        kernel.state().title.assign(title.data(), title.size());
        kernel.state().title_changed = true;
    }
}

} // namespace corehost::conpty

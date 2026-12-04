#pragma once

#include "condrv_io.hpp"
#include "os/Console/conmsgl1.h"
#include "win32/string.hpp"

#include <Windows.h>

namespace corehost::coreio
{

// CONSOLE_IO_CONNECT 的 body 只有在 InputSize 足够时才包含
// CONSOLE_SERVER_MSG；其他 CONNECT 形状返回 nullptr。
[[nodiscard]] inline const CONSOLE_SERVER_MSG *server_info(const io_msg &message) noexcept
{
    if (message.descriptor.InputSize < sizeof(CONSOLE_SERVER_MSG))
    {
        return nullptr;
    }
    return reinterpret_cast<const CONSOLE_SERVER_MSG *>(message.body);
}

// CONSOLE_SERVER_MSG::TitleLength 是字节数，不是 wchar_t 数量；标题不包含
// 末尾 NUL，并且必须能在 Title 数组内找到 NUL。失败时返回空 view。
[[nodiscard]] inline win32::u16cstring_view server_title(const CONSOLE_SERVER_MSG &connect_info) noexcept
{
    if (connect_info.TitleLength > sizeof(connect_info.Title) - sizeof(WCHAR) ||
        (connect_info.TitleLength % sizeof(WCHAR)) != 0)
    {
        return {};
    }

    const auto title_chars = connect_info.TitleLength / sizeof(WCHAR);
    if (connect_info.Title[title_chars] != L'\0')
    {
        return {};
    }
    return {reinterpret_cast<const char16_t *>(connect_info.Title), title_chars};
}

} // namespace corehost::coreio

// 已协商会话的初始窗口标题来自 CONNECT body：
//   - 有标题：返回借用视图（client 退出后拼进窗口标题）；
//   - 无 body / 空标题 / 非法 TitleLength：空视图，不读越界。

#include "window_initializer.hpp"

#include "console_server_msg.hpp"
#include "condrv_io.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

#include <Windows.h>

namespace
{
int failures = 0;

void check(bool condition, const char *what)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

void set_title(CONSOLE_SERVER_MSG &info, std::u16string_view title)
{
    std::memcpy(info.Title, title.data(), title.size() * sizeof(WCHAR));
    info.Title[title.size()] = L'\0';
    info.TitleLength = static_cast<ULONG>(title.size() * sizeof(WCHAR));
}
} // namespace

int main()
{
    corehost::coreio::io_msg message{};
    message.descriptor.InputSize = sizeof(CONSOLE_SERVER_MSG);
    auto *info = reinterpret_cast<CONSOLE_SERVER_MSG *>(message.body);
    *info = CONSOLE_SERVER_MSG{};

    // 1) 正常标题。
    {
        constexpr std::u16string_view expected = u"PowerShell";
        set_title(*info, expected);
        const auto view = corehost::window::connected_window_title(message);
        check(std::u16string_view{view.data(), view.size()} == expected, "body title must be returned");
    }

    // 2) 空标题。
    {
        set_title(*info, u"");
        check(corehost::window::connected_window_title(message).empty(), "empty title must stay empty");
    }

    // 3) 非法 TitleLength（奇数）：不能猜半个 wchar。
    {
        set_title(*info, u"abc");
        info->TitleLength = 3;
        check(corehost::window::connected_window_title(message).empty(), "odd title length must be rejected");
    }

    // 4) 没有 body。
    {
        corehost::coreio::io_msg empty{};
        check(corehost::window::connected_window_title(empty).empty(), "missing body must yield an empty title");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "connected window title test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("connected window title test passed\n");
    return EXIT_SUCCESS;
}

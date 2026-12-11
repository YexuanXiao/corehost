// 窗口的初始尺寸与标题由 app 在 start() 之前设置（state_analysis.md 4.3 D2）。
// 窗口在 start() 里创建，创建参数必须来自 set_initial_size / set_initial_title，
// 而不是构造期的固定值。这里直接验证这两个设置入口生效。

#include "test_noop_receiver.hpp"

#include "real_window_source.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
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
} // namespace

int main()
{
    corehost::window::test::noop_receiver receiver;
    corehost::config::corehost_config config{};
    corehost::window::real_window_source<corehost::window::test::noop_receiver> source{config, {}, receiver};

    source.set_initial_size(SIZE{320, 180});
    source.set_initial_title(u"initial-state-title");
    source.start();

    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "window creation failed\n");
        return EXIT_FAILURE;
    }

    RECT rect{};
    check(::GetWindowRect(source.handle(), &rect) != FALSE, "GetWindowRect failed");
    check(rect.right - rect.left == 320, "window width does not match initial size");
    check(rect.bottom - rect.top == 180, "window height does not match initial size");

    wchar_t title[128]{};
    const auto title_length = ::GetWindowTextW(source.handle(), title, static_cast<int>(std::size(title)));
    const auto expected_title = std::u16string_view{u"initial-state-title"};
    const auto actual_title =
        std::u16string_view{reinterpret_cast<const char16_t *>(title), static_cast<std::size_t>(title_length)};
    check(actual_title == expected_title, "window title does not match initial title");

    source.stop_and_join();

    if (failures != 0)
    {
        std::fprintf(stderr, "window initial state test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("window initial state test passed\n");
    return EXIT_SUCCESS;
}

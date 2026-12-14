// 启动目标决策：显式命令行 → 注册表默认 shell → shell::get_shell() 探测，
// 同时决定工作目录走 lpCurrentDirectory 还是 pwsh 命令行参数。
#include "launch_target.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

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

corehost::config::corehost_config make_config(std::u16string path = {}, std::u16string title = {})
{
    corehost::config::corehost_config config{};
    config.launch.default_shell_path = std::move(path);
    config.launch.default_shell_title = std::move(title);
    return config;
}
} // namespace

int main()
{
    using corehost::cli::launch_target;

    // 1) 显式命令行 + 配置标题：显式命令行优先，保留原样。
    {
        auto config = make_config({}, u"Configured");
        const auto target = launch_target{u"cmd.exe /c echo hi", std::move(config.launch), {}};
        check(target.command_line == u"cmd.exe /c echo hi", "explicit command line wins");
        check(target.title == u"Configured", "configured title is used");
        check(target.working_directory.empty(), "no working directory override");
        check(config.launch.default_shell_title.empty(), "title ownership moved out of the config");
    }

    // 2) 空命令行 + 完整注册表配置：直接采用，不触发探测。
    {
        auto config = make_config(u"C:\\configured\\pwsh.exe", u"Configured");
        const auto target = launch_target{{}, std::move(config.launch), {}};
        check(target.command_line == u"C:\\configured\\pwsh.exe", "registry path used");
        check(target.title == u"Configured", "registry title used");
        check(config.launch.default_shell_path.empty(), "path ownership moved out of the config");
        check(config.launch.default_shell_title.empty(), "title ownership moved out of the config");
    }

    // 3) 空命令行 + 空配置：回落到真实探测结果。
    {
        auto config = make_config();
        const auto target = launch_target{{}, std::move(config.launch), {}};
        check(!target.command_line.empty(), "detected path is used");
        check(!target.title.empty(), "detected name is used as title");
    }

    // 4) 显式 client 命令行、缺标题：标题是完整命令行。
    {
        auto config = make_config();
        const auto target = launch_target{u"cmd.exe", std::move(config.launch), {}};
        check(target.command_line == u"cmd.exe", "command line preserved");
        check(target.title == u"cmd.exe", "full client command line is the title");
    }

    // 5) 带引号和参数的 client 命令行：标题保留完整命令行。
    {
        auto config = make_config();
        const auto target =
            launch_target{u"\"C:\\Windows\\System32\\cmd.exe\" /c echo hi", std::move(config.launch), {}};
        check(target.title == u"\"C:\\Windows\\System32\\cmd.exe\" /c echo hi", "full quoted command title");
    }

    // 6) 显式 pwsh.exe 不是 get_shell() 探测结果：不注入，走 lpCurrentDirectory。
    {
        auto config = make_config();
        const auto target = launch_target{u"pwsh.exe -NoLogo", std::move(config.launch), u"..\\src"};
        check(target.command_line == u"pwsh.exe -NoLogo", "explicit pwsh is not injected");
        check(target.working_directory == u"..\\src", "explicit pwsh uses working directory override");
    }

    // 7) 注册表 pwsh.exe 同样不是探测结果：不注入。
    {
        auto config = make_config(u"C:\\configured\\pwsh.exe", u"Configured");
        const auto target = launch_target{{}, std::move(config.launch), u"..\\src"};
        check(target.command_line == u"C:\\configured\\pwsh.exe", "registry pwsh is not injected");
        check(target.working_directory == u"..\\src", "registry pwsh uses working directory override");
    }

    // 8) 探测到 pwsh 时才注入，路径保持原样。
    {
        const auto detected = shell::get_shell();
        auto config = make_config();
        const auto target = launch_target{{}, std::move(config.launch), u"..\\src"};
        if (detected.kind == shell::shell_kind::pwsh)
        {
            check(target.command_line == detected.path + u" -WorkingDirectory \"..\\src\"",
                  "detected pwsh appends working directory");
            check(target.working_directory.empty(), "appended path is not also passed as lpCurrentDirectory");
        }
        else
        {
            check(target.command_line == detected.path, "non-pwsh command line unchanged");
            check(target.working_directory == u"..\\src", "non-pwsh uses working directory override");
        }
    }

    // 9) Embedded quotes and trailing backslashes must round-trip through the
    // same argument parser used by the consumer.
    {
        std::u16string encoded = u"pwsh.exe ";
        win32::append_quoted_argument(encoded, u"a\"b");
        check(encoded == u"pwsh.exe \"a\\\"b\"", "embedded quote is escaped");
        win32::command_line_view parser{
            win32::u16cstring_view{encoded.data(), encoded.size()}};
        (void)parser.next();
        check(parser.next() == u"a\"b", "embedded quote round-trips");
    }
    {
        std::u16string encoded = u"pwsh.exe ";
        win32::append_quoted_argument(encoded, u"C:\\dir\\");
        check(encoded == u"pwsh.exe \"C:\\dir\\\\\"", "trailing backslash is doubled");
        win32::command_line_view parser{
            win32::u16cstring_view{encoded.data(), encoded.size()}};
        (void)parser.next();
        check(parser.next() == u"C:\\dir\\", "trailing backslash round-trips");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "%d failures\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("launch target test passed\n");
    return EXIT_SUCCESS;
}

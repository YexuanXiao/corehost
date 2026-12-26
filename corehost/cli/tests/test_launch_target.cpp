// 启动目标决策：显式命令行 → 注册表默认 shell → shell::get_shell() 探测，
// 工作目录统一通过 launch_target::starting_directory 传给进程创建。
#include "launch_target.hpp"
#include "win32/command_line.hpp"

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
        check(target.starting_directory.empty(), "no working directory override");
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

    // 3) 空命令行 + 空配置：回落到真实探测结果，并给路径加引号。
    {
        const auto detected = shell::get_shell();
        auto config = make_config();
        const auto target = launch_target{{}, std::move(config.launch), {}};
        std::u16string expected;
        win32::append_quoted_argument(expected, detected.path);
        check(target.command_line == expected, "detected shell path is quoted");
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

    // 6) 显式 pwsh.exe：命令行保持原样，工作目录走普通进程参数。
    {
        auto config = make_config();
        const auto target = launch_target{u"pwsh.exe -NoLogo", std::move(config.launch), u"..\\src"};
        check(target.command_line == u"pwsh.exe -NoLogo", "explicit pwsh command line preserved");
        check(target.starting_directory == u"..\\src", "explicit pwsh uses working directory override");
    }

    // 7) 注册表 pwsh.exe：命令行保持原样。
    {
        auto config = make_config(u"C:\\configured\\pwsh.exe", u"Configured");
        const auto target = launch_target{{}, std::move(config.launch), u"..\\src"};
        check(target.command_line == u"C:\\configured\\pwsh.exe", "registry pwsh command line preserved");
        check(target.starting_directory == u"..\\src", "registry pwsh uses working directory override");
    }

    // 8) 探测到默认 shell：路径加引号，工作目录统一走进程创建。
    {
        const auto detected = shell::get_shell();
        auto config = make_config();
        const auto target = launch_target{{}, std::move(config.launch), u"..\\src"};
        std::u16string expected;
        win32::append_quoted_argument(expected, detected.path);
        check(target.command_line == expected, "detected shell path is quoted");
        check(target.starting_directory == u"..\\src", "detected shell uses working directory override");
    }

    // 9) Embedded quotes and trailing backslashes must round-trip through the
    // same argument parser used by the consumer.
    {
        std::u16string encoded = u"pwsh.exe ";
        win32::append_quoted_argument(encoded, u"a\"b");
        check(encoded == u"pwsh.exe \"a\\\"b\"", "embedded quote is escaped");
        win32::command_line_view parser{win32::u16cstring_view{encoded.data(), encoded.size()}};
        (void)parser.next();
        check(parser.next() == u"a\"b", "embedded quote round-trips");
    }
    {
        std::u16string encoded = u"pwsh.exe ";
        win32::append_quoted_argument(encoded, u"C:\\dir\\");
        check(encoded == u"pwsh.exe \"C:\\dir\\\\\"", "trailing backslash is doubled");
        win32::command_line_view parser{win32::u16cstring_view{encoded.data(), encoded.size()}};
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

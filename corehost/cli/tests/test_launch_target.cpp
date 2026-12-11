// 启动目标解析：显式命令行 → 注册表默认 shell → shell::get_shell() 探测。
// 探测会真的查文件系统，所以只在"确实缺项"的用例里依赖它：断言非空即可
// （任何 Windows 上至少能找到 cmd.exe）。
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
    using corehost::cli::resolve_launch;

    // 1) 显式命令行 + 配置标题：两者都按原样采用。
    {
        auto config = make_config({}, u"Configured");
        const auto target = resolve_launch(u"cmd.exe /c echo hi", config.launch);
        check(target.command_line == u"cmd.exe /c echo hi", "explicit command line wins");
        check(target.title == u"Configured", "configured title is used");
        check(config.launch.default_shell_title.empty(), "title ownership moved out of the config");
    }

    // 2) 空命令行 + 完整注册表配置：直接采用，不触发探测。
    {
        auto config = make_config(u"C:\\configured\\pwsh.exe", u"Configured");
        const auto target = resolve_launch({}, config.launch);
        check(target.command_line == u"C:\\configured\\pwsh.exe", "registry path used");
        check(target.title == u"Configured", "registry title used");
        check(config.launch.default_shell_path.empty(), "path ownership moved out of the config");
        check(config.launch.default_shell_title.empty(), "title ownership moved out of the config");
    }

    // 3) 空命令行 + 空配置：回落到真实探测结果（这里只能断言非空）。
    {
        auto config = make_config();
        const auto target = resolve_launch({}, config.launch);
        check(!target.command_line.empty(), "detected path is used");
        check(!target.title.empty(), "detected name is used as title");
    }

    // 4) 显式 client 命令行、缺标题：标题是完整命令行，且不触发默认 shell 探测。
    {
        auto config = make_config();
        const auto target = resolve_launch(u"cmd.exe", config.launch);
        check(target.command_line == u"cmd.exe", "command line preserved");
        check(target.title == u"cmd.exe", "full client command line is the title");
    }

    // 5) 带引号和参数的 client 命令行：标题保留完整命令行。
    {
        auto config = make_config();
        const auto target = resolve_launch(u"\"C:\\Windows\\System32\\cmd.exe\" /c echo hi", config.launch);
        check(target.title == u"\"C:\\Windows\\System32\\cmd.exe\" /c echo hi", "full quoted command title");
    }

    // 6) 不是默认 shell 的显式命令：不会退回 get_shell() 的 PowerShell 标题。
    {
        auto config = make_config();
        const auto target = resolve_launch(u"not-the-default-shell.exe", config.launch);
        check(target.title == u"not-the-default-shell.exe", "no default shell fallback for explicit command");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "%d failures\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("launch target test passed\n");
    return EXIT_SUCCESS;
}

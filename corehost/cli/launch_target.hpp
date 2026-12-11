#pragma once

#include <string>
#include <string_view>

#include "libconfig/config.hpp"
#include "shell/shell.hpp"

namespace corehost::cli
{

struct launch_target
{
    std::u16string title;
    std::u16string command_line;
};

// 启动目标解析顺序：
//   1) 显式 client 命令行非空 → 直接使用完整命令行作为目标；
//   2) 否则用注册表里的 launch.default_shell_path；
//   3) 注册表也为空 → 交给 shell::get_shell() 探测。
// 标题优先用配置标题；显式 client 命令行没有配置标题时，标题就是完整的
// client 命令行，不再调用 get_shell() 探测默认 shell。
//
// get_shell() 要做文件存在性检查，因此只在确实需要时调用一次。
// launch 的字段会被"移走"而不是复制：调用方解析后不再需要这两项配置。
inline launch_target resolve_launch(std::u16string_view command_line, config::launch_config &launch)
{
    launch_target target;
    target.title = std::move(launch.default_shell_title);

    if (!command_line.empty())
    {
        target.command_line.assign(command_line);
        if (target.title.empty())
        {
            target.title.assign(command_line);
        }
        return target;
    }

    if (!launch.default_shell_path.empty())
    {
        target.command_line = std::move(launch.default_shell_path);
    }

    if (target.command_line.empty() || target.title.empty())
    {
        auto detected = shell::get_shell();
        if (target.command_line.empty())
        {
            target.command_line = std::move(detected.path);
        }
        if (target.title.empty())
        {
            // name 指向静态字面量，detected 析构后仍有效。
            target.title.assign(detected.name.data(), detected.name.size());
        }
    }
    return target;
}

} // namespace corehost::cli

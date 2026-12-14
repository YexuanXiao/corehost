#pragma once

#include <string>
#include <string_view>
#include <utility>

#include "win32/command_line.hpp"
#include "libconfig/config.hpp"
#include "shell/shell.hpp"

namespace corehost::cli
{
struct launch_target
{
    std::u16string title;
    std::u16string command_line;
    win32::u16cstring_view working_directory;

    launch_target() = delete;

    launch_target(win32::u16cstring_view client_command_line, config::launch_config &&launch,
                  win32::u16cstring_view requested_working_directory)
    {
        const auto detected_shell = resolve_launch_source(client_command_line, std::move(launch));
        apply_working_directory(detected_shell, requested_working_directory);
    }

  private:
    [[nodiscard]] shell::shell_kind resolve_launch_source(win32::u16cstring_view client_command_line,
                                                          config::launch_config &&launch)
    {
        title = std::move(launch.default_shell_title);

        if (!client_command_line.empty())
        {
            command_line.assign(client_command_line.data(), client_command_line.size());
            if (title.empty())
            {
                title.assign(client_command_line.data(), client_command_line.size());
            }
            return shell::shell_kind::other;
        }

        if (!launch.default_shell_path.empty())
        {
            command_line = std::move(launch.default_shell_path);
        }

        if (command_line.empty())
        {
            auto detected = shell::get_shell();
            command_line = std::move(detected.path);
            if (title.empty())
            {
                title.assign(detected.name.data(), detected.name.size());
            }
            return detected.kind;
        }

        if (title.empty())
        {
            auto detected = shell::get_shell();
            title.assign(detected.name.data(), detected.name.size());
        }
        return shell::shell_kind::other;
    }

    void apply_working_directory(shell::shell_kind detected_shell, win32::u16cstring_view requested_working_directory)
    {
        if (requested_working_directory.empty())
        {
            return;
        }

        if (detected_shell == shell::shell_kind::pwsh)
        {
            command_line.append(u" -WorkingDirectory ");
            win32::append_quoted_argument(command_line, requested_working_directory);
            return;
        }

        working_directory = requested_working_directory;
    }
};
} // namespace corehost::cli

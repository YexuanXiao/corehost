#pragma once

#include <string>
#include <string_view>
#include <utility>

#include "libconfig/config.hpp"
#include "shell/shell.hpp"
#include "win32/command_line.hpp"
#include "win32/string.hpp"

namespace corehost::cli
{
struct launch_target
{
    std::u16string title;
    std::u16string command_line;
    win32::u16cstring_view starting_directory;

    launch_target() = delete;

    launch_target(win32::u16cstring_view client_command_line, config::launch_config &&launch,
                  win32::u16cstring_view requested_starting_directory)
    {
        resolve_launch_source(client_command_line, std::move(launch));
        if (!requested_starting_directory.empty())
        {
            starting_directory = requested_starting_directory;
        }
    }

  private:
    void resolve_launch_source(win32::u16cstring_view client_command_line, config::launch_config &&launch)
    {
        title = std::move(launch.default_shell_title);

        if (!client_command_line.empty())
        {
            command_line.assign(client_command_line.data(), client_command_line.size());
            if (title.empty())
            {
                title.assign(client_command_line.data(), client_command_line.size());
            }
            return;
        }

        if (!launch.default_shell_path.empty())
        {
            command_line = std::move(launch.default_shell_path);
        }

        if (command_line.empty())
        {
            auto detected = shell::get_shell();
            if (!detected.path.empty())
            {
                win32::append_quoted_argument(command_line, detected.path);
            }
            if (title.empty())
            {
                title.assign(detected.name.data(), detected.name.size());
            }
            return;
        }

        if (title.empty())
        {
            auto detected = shell::get_shell();
            title.assign(detected.name.data(), detected.name.size());
        }
    }
};
} // namespace corehost::cli

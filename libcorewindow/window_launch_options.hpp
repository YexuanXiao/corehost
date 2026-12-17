#pragma once

#include <Windows.h>

namespace corehost::window
{
// Initial window placement taken from STARTUPINFO or CONSOLE_SERVER_MSG.
// Pixel sizes and lnk/registry settings are intentionally not represented here.
struct window_launch_options
{
    bool use_position{};
    int x{CW_USEDEFAULT};
    int y{CW_USEDEFAULT};
    bool use_show_window{};
    WORD show_window{SW_SHOWNORMAL};

    [[nodiscard]] static window_launch_options from_startup_info(const STARTUPINFOW &startup) noexcept
    {
        window_launch_options options;
        if ((startup.dwFlags & STARTF_USEPOSITION) != 0)
        {
            options.use_position = true;
            options.x = static_cast<int>(startup.dwX);
            options.y = static_cast<int>(startup.dwY);
        }
        if ((startup.dwFlags & STARTF_USESHOWWINDOW) != 0)
        {
            options.use_show_window = true;
            options.show_window = startup.wShowWindow;
        }
        return options;
    }
};
} // namespace corehost::window

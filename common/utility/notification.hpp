#pragma once
#include <span>
#include <string_view>
#include "win32/string.hpp"

namespace notification
{

struct action
{
    win32::u16cstring_view label;
    win32::u16cstring_view arguments;
};

void send(win32::u16cstring_view title, win32::u16cstring_view body, std::span<const action> action_buttons = {},
          bool sound = true) noexcept;

void show_elevated_notification(std::u16string_view report_path) noexcept;
void show_not_found_notification(std::u16string_view report_path) noexcept;
void send_launch_failure(win32::u16cstring_view command_line) noexcept;
void send_not_packaged() noexcept;

} // namespace notification

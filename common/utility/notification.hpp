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

} // namespace notification

#pragma once

#include "win32/string.hpp"

namespace notification
{

struct elevated_notification_text
{
    win32::u16cstring_view title;
    win32::u16cstring_view body_report;
    win32::u16cstring_view body;
};

struct no_terminal_notification_text
{
    win32::u16cstring_view title;
    win32::u16cstring_view body_report;
    win32::u16cstring_view body;
};

struct launch_failure_notification_text
{
    win32::u16cstring_view head;
    win32::u16cstring_view tail;
};

struct not_packaged_notification_text
{
    win32::u16cstring_view title;
    win32::u16cstring_view body;
};

const elevated_notification_text &localized_elevated_notification() noexcept;
const no_terminal_notification_text &localized_no_terminal_notification() noexcept;
const launch_failure_notification_text &localized_launch_failure_notification() noexcept;
const not_packaged_notification_text &localized_not_packaged_notification() noexcept;

win32::u16cstring_view localized_open_report() noexcept;
win32::u16cstring_view localized_install_terminal() noexcept;

} // namespace notification

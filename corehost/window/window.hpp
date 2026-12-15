#pragma once

#include <string>
#include <string_view>
#include "libconfig/config.hpp"
#include "win32/string.hpp"

namespace corehost::window
{

// Window-mode entry point. It creates the ConDrv server, then the in-process
// console session, and finally starts the top-level window.
void window_entry(win32::u16cstring_view title, std::u16string client_command_line,
                  win32::u16cstring_view starting_directory, const config::corehost_config &config);

} // namespace corehost::window

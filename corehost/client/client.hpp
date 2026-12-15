#pragma once
#include <windows.h>

#include <string>
#include <string_view>

#include "window/window_client_process.hpp"
#include "win32/error.hpp"
#include "win32/string.hpp"
#include "win32/process_information.hpp"

namespace corehost::client
{

inline void client_entry(win32::u16cstring_view title, std::u16string client_command_line,
                         win32::u16cstring_view starting_directory)
{
    STARTUPINFOW si{sizeof(si)};
    si.lpTitle = title.empty() ? nullptr : const_cast<LPWSTR>(reinterpret_cast<const wchar_t *>(title.c_str()));

    // 启动失败时守卫在析构时发通知；成功了才 release()。
    // 守卫只记视图，因此下面不能把 client_command_line 移走。
    window::launch_guard guard{client_command_line};

    const auto current_directory_storage = window::details::resolve_starting_directory(starting_directory);
    const auto current_directory = corehost::utility::as_win32_c_str(
        win32::u16cstring_view{current_directory_storage.data(), current_directory_storage.size()});
    // 返回后 pi 析构 → CloseHandle(hThread) + CloseHandle(hProcess) → 进程退出
    win32::process_information pi{};
    // lpApplicationName=NULL, lpCommandLine=full command line
    // (CreateProcessW may modify lpCommandLine, so pass .data() of mutable wstring)
    if (!::CreateProcessW(nullptr, reinterpret_cast<LPWSTR>(client_command_line.data()), nullptr, nullptr, FALSE,
                          CREATE_NEW_CONSOLE, nullptr, current_directory, &si,
                          reinterpret_cast<::PPROCESS_INFORMATION>(&pi)))
    {
        return; // guard 析构 → 发送启动失败通知
    }
    guard.release();
}

} // namespace corehost::client

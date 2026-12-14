#pragma once

#include "libconfig/config.hpp"
#include "ntapi/condrv.hpp"
#include "utility/abi_string.hpp"
#include "win32/error.hpp"
#include "win32/handle.hpp"
#include "win32/process_information.hpp"
#include "win32/wait.hpp"
#include "win32/string.hpp"
#include "utility/env.hpp"

#include <Windows.h>
#include <ShlObj.h>

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace corehost::window
{

namespace details
{
[[nodiscard]] inline std::u16string current_directory()
{
    std::u16string result;
    const auto required = ::GetCurrentDirectoryW(0, nullptr);
    if (required == 0)
    {
        return result;
    }
    result.resize_and_overwrite(required, [](char16_t *data, size_t capacity) {
        return static_cast<size_t>(
            ::GetCurrentDirectoryW(static_cast<DWORD>(capacity), reinterpret_cast<wchar_t *>(data)));
    });
    return result;
}

[[nodiscard]] inline std::u16string profile_directory()
{
    PWSTR raw = nullptr;
    if (FAILED(::SHGetKnownFolderPath(FOLDERID_Profile, KF_FLAG_DEFAULT, nullptr, &raw)))
    {
        return current_directory();
    }
    std::u16string result{utility::as_u16(std::wstring_view{raw})};
    ::CoTaskMemFree(raw);
    return result;
}

// 就地添加 \\?\ 前缀：先在原字符串上插入前缀，再按需把 \\server\share 改写成
// \\?\UNC\server\share，整个过程不分配新的临时字符串。
[[nodiscard]] inline std::u16string extended_length_path(std::u16string path)
{
    if (path.size() < MAX_PATH)
    {
        return path;
    }
    if (path.starts_with(u"\\\\?\\") || path.starts_with(u"\\\\.\\"))
    {
        return path;
    }
    if (path.starts_with(u"\\\\"))
    {
        path.replace(0, 2, u"\\\\?\\UNC\\");
        return path;
    }
    path.insert(0, u"\\\\?\\");
    return path;
}
} // namespace details

// Launches the console client after the in-process ConDrv server and console
// session exist. The client must inherit the console reference and the
// \Input/\Output client handles.
class window_client_process
{
  public:
    // command_line 以可写引用传入：CreateProcessW 会就地修改它，而所有权
    // 属于调用方的 launch_guard（启动失败时用它做提示）。
    window_client_process(win32::handle_view server, win32::u16cstring_view title, std::u16string &command_line,
                          win32::u16cstring_view working_directory_override, const config::corehost_config &config)
    {
        assert(!command_line.empty());

        auto reference = condrv::create_client_handle(server, u"\\Reference");

        auto input = condrv::create_client_handle(server, u"\\Input", true);
        auto output = condrv::create_client_handle(server, u"\\Output", true);

        win32::handle error;
        if (::DuplicateHandle(::GetCurrentProcess(), output.get(), ::GetCurrentProcess(), error.put(), 0, TRUE,
                              DUPLICATE_SAME_ACCESS) == FALSE)
        {
            win32::throw_last_error();
        }

        std::u16string working_directory;
        if (!working_directory_override.empty())
        {
            working_directory.assign(working_directory_override.data(), working_directory_override.size());
        }
        else if (config.window_behavior.inherit_working_directory)
        {
            working_directory = details::current_directory();
        }
        else
        {
            working_directory = details::profile_directory();
        }
        working_directory = details::extended_length_path(std::move(working_directory));

        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = input.get();
        startup.StartupInfo.hStdOutput = output.get();
        startup.StartupInfo.hStdError = error.get();
        if (!title.empty())
        {
            startup.StartupInfo.lpTitle = const_cast<wchar_t *>(reinterpret_cast<const wchar_t *>(title.c_str()));
        }

        win32::proc_thread_attribute_list<2> attributes;
        startup.lpAttributeList = attributes.get();

        HANDLE handles[3] = {input.get(), output.get(), error.get()};
        if (::UpdateProcThreadAttribute(attributes.get(), 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                                        sizeof(handles), nullptr, nullptr) == FALSE)
        {
            win32::throw_last_error();
        }

        HANDLE reference_value = reference.get();
        if (::UpdateProcThreadAttribute(attributes.get(), 0, condrv::proc_thread_attribute_console_reference,
                                        &reference_value, sizeof(reference_value), nullptr, nullptr) == FALSE)
        {
            win32::throw_last_error();
        }

        if (::CreateProcessW(nullptr, reinterpret_cast<LPWSTR>(command_line.data()), nullptr, nullptr, TRUE,
                             EXTENDED_STARTUPINFO_PRESENT, nullptr,
                             reinterpret_cast<LPCWSTR>(working_directory.c_str()), &startup.StartupInfo,
                             reinterpret_cast<PPROCESS_INFORMATION>(&process_)) == FALSE)
        {
            win32::throw_last_error();
        }
    }

    ~window_client_process() = default;

    window_client_process(const window_client_process &) = delete;
    window_client_process &operator=(const window_client_process &) = delete;

    void terminate() noexcept
    {
        assert(process_.h_process.valid());
        (void)::TerminateProcess(process_.h_process.get(), 0);
    }

    [[nodiscard]] win32::handle_view process() const noexcept
    {
        return process_.h_process.view();
    }

    [[nodiscard]] DWORD process_id() const noexcept
    {
        return process_.process_id;
    }

    void wait()
    {
        const auto result = win32::wait_one(process_.h_process, INFINITE);
        assert(result.signaled());
    }

  private:
    win32::process_information process_;
};

// 启动失败守卫：构造之后到 release() 之前析构，就说明启动没有成功，
// 守卫不持有字符串，只记一个视图，因此调用方必须保证命令行的生命期覆盖
// 守卫（通常就是所在函数的参数），并且不要在守卫存活期间把它移走。
//
//     notification::launch_guard guard{command_line};
//     child_process child{command_line, ...};   // 抛异常 → 守卫在栈展开时提示
//     guard.release();
class launch_guard
{
  public:
    explicit launch_guard(win32::u16cstring_view command_line) noexcept : command_line_{command_line}
    {
    }

    launch_guard(const launch_guard &) = delete;
    launch_guard &operator=(const launch_guard &) = delete;

    ~launch_guard()
    {
        if (!released_)
        {
            env::send_launch_failure(command_line_);
        }
    }

    void release() noexcept
    {
        released_ = true;
    }

  private:
    win32::u16cstring_view command_line_;
    bool released_{};
};

} // namespace corehost::window

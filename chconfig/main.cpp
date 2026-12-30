#include <Windows.h>
#include <winioctl.h>
#include <winternl.h>

#include <string>

#include "console_arguments.hpp"
#include "default_registration.hpp"
#include "messages.hpp"
#include "shell/shell.hpp"
#include "utility/abi_string.hpp"
#include "utility/notification.hpp"
#include "utility/welcome_info.hpp"
#include "win32/command_line.hpp"
#include "win32/process_information.hpp"
#include "win32/string.hpp"
#include "win32/wait.hpp"

#pragma comment(lib, "ntdll.lib")

// Exported by ntdll.lib and can most efficiently query whether a HANDLE references a console.
// Since the user mode header isn't provided, all needed declarations are declared manually.
extern "C" NTSYSAPI NTSTATUS NTAPI NtQueryVolumeInformationFile(HANDLE handle, PIO_STATUS_BLOCK ioStatus,
                                                                PVOID information, ULONG length,
                                                                ULONG informationClass);

struct FILE_FS_DEVICE_INFORMATION
{
    DEVICE_TYPE DeviceType;
    ULONG Characteristics;
};

#define FileFsDeviceInformation 4

bool is_console()
{
    const auto handle = ::GetStdHandle(STD_OUTPUT_HANDLE);
    IO_STATUS_BLOCK iosb{};
    FILE_FS_DEVICE_INFORMATION info{};
    const auto status = NtQueryVolumeInformationFile(handle, &iosb, &info, sizeof(info), FileFsDeviceInformation);
    return (NT_SUCCESS(status)) && (info.DeviceType == FILE_DEVICE_CONSOLE);
}

void launch_default_shell()
{
    const auto detected = ::shell::get_shell();
    if (detected.path.empty())
    {
        return;
    }

    std::u16string command_line;
    win32::append_quoted_argument(command_line, detected.path);

    STARTUPINFOW startup{sizeof(startup)};
    win32::process_information process{};
    if (!::CreateProcessW(nullptr, reinterpret_cast<LPWSTR>(command_line.data()), nullptr, nullptr, TRUE, 0, nullptr,
                          nullptr, &startup, reinterpret_cast<::PPROCESS_INFORMATION>(&process)))
    {
        notification::send_launch_failure(win32::u16cstring_view{command_line.data(), command_line.size()});
        return;
    }

    (void)win32::wait_one(process.h_process, INFINITE);
}

void press_anykey_to_continue()
{
    const auto h = ::GetStdHandle(STD_INPUT_HANDLE);
    INPUT_RECORD rec;
    DWORD read;
    while (ReadConsoleInput(h, &rec, 1, &read))
    {
        if (rec.EventType == KEY_EVENT && rec.Event.KeyEvent.bKeyDown)
            return;
    }
}

int main(int argc, char *argv[])
{
    if (!is_console())
    {
        return 0;
    }

    const auto command_line = corehost::utility::as_u16(win32::wcstring_view{::GetCommandLineW()});
    const auto args = chconfig::console_arguments{command_line};

    if (args.help())
    {
        chconfig::messages::write_help();
        return 0;
    }

    if (args.welcome())
    {
        chconfig::messages::write_welcome();
        press_anykey_to_continue();
        return 0;
    }

    if (args.register_default() || args.unregister_default())
    {
        chconfig::set_default_terminal(args.register_default(), args.unregister_default());
        return 0;
    }

    if (argc > 1)
    {
        return 0;
    }

    if (welcome_info::disabled())
    {
        chconfig::messages::write_help();
        return 0;
    }

    chconfig::messages::write_welcome();
    welcome_info::disable();
    launch_default_shell();
    return 0;
}

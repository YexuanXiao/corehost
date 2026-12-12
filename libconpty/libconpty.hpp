#pragma once

#ifndef LIBCONPTY_IMPLEMENTATION
#include "winconpty.h"
#else
#define WIN32_NO_STATUS
#include <windows.h>
#undef WIN32_NO_STATUS
#include "winconpty.h"
#include <winternl.h>
#include <winioctl.h>
#include <wow64apiset.h>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <algorithm>
#include <cstdio>
#include <ntstatus.h>

#include "win32/handle.hpp"
#include "win32/hresult.hpp"
#include "win32/process_information.hpp"
#include "win32/string.hpp"
#include "shell/shell.hpp"

#endif

#include "win32/process_information.hpp"

#ifdef LIBCONPTY_IMPLEMENTATION

// EnsureDriverLoaded 直接调用 NtSetSystemInformation。ntdll.lib 导出了它，
// 而 winternl.h 不声明，因此声明由本文件给出、导入由链接器静态解析。
#pragma comment(lib, "ntdll.lib")

#ifdef CONPTY_NO_CPP_STDLIB

namespace stdext
{
class exception;
}

void std::_Xlength_error(const char *)
{
    std::abort();
}

// 同上：std::u16string 的分配失败分支会调用它。DLL 不链接 msvcp140，
// 由这里就地提供，避免变成 std::_Xbad_alloc 的 msvcp140 导入。
[[noreturn]] void std::_Xbad_alloc()
{
    std::abort();
}
#pragma warning(push)
#pragma warning(disable : 4273)
extern std::_Prhand std::_Raise_handler = nullptr;
#pragma warning(pop)

#endif // CONPTY_NO_CPP_STDLIB

namespace console
{

// 实现函数统一返回 Win32 错误码（ERROR_SUCCESS 表示成功），只有 extern "C"
// 导出函数负责把 Win32 错误码转换成 HRESULT。
inline DWORD NtStatusToWin32(LONG status) noexcept
{
    if (status >= 0)
        return ERROR_SUCCESS;
    return static_cast<DWORD>(::RtlNtStatusToDosError(static_cast<NTSTATUS>(status)));
}

constexpr win32::wcstring_view kConDrvServer = {L"\\Device\\ConDrv\\Server"};
constexpr win32::wcstring_view kConDrvReference = {L"\\Reference"};
constexpr size_t kInheritedHandlesCount = 4; // server + stdin + stdout + signal

struct SYSTEM_CONSOLE_INFORMATION
{
    ULONG DriverLoaded : 1;
    ULONG Spare : 31;
};

constexpr DWORD SystemConsoleInformation = 132;

extern "C" NTSTATUS NTAPI NtSetSystemInformation(IN ULONG SystemInformationClass,
                                                 IN OUT PVOID SystemInformation OPTIONAL,
                                                 IN ULONG SystemInformationLength);

DWORD EnsureDriverLoaded() noexcept
{
    SYSTEM_CONSOLE_INFORMATION info{.DriverLoaded = TRUE};
    return NtStatusToWin32(NtSetSystemInformation(SystemConsoleInformation, &info, sizeof(info)));
}

DWORD OpenConDrvHandle(win32::handle &h, win32::wcstring_view name, win32::handle_view rootDir,
                       bool inheritable) noexcept
{
    UNICODE_STRING uname{.Length = static_cast<USHORT>(name.size() * sizeof(wchar_t)),
                         .MaximumLength = static_cast<USHORT>(name.size() * sizeof(wchar_t)),
                         .Buffer = const_cast<PWSTR>(name.data())};
    OBJECT_ATTRIBUTES oa{};
    InitializeObjectAttributes(&oa, &uname, inheritable ? OBJ_INHERIT : 0ul, rootDir.get(), nullptr);
    IO_STATUS_BLOCK iosb{};
    return NtStatusToWin32(::NtCreateFile(h.put(), GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE, &oa, &iosb, nullptr,
                                          FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                          FILE_OPEN, 0ul, nullptr, 0ul));
}

std::u16string FindSystemConhostPath([[maybe_unused]] bool native) noexcept
{
    constexpr std::u16string_view prefix = u"\\\\?\\";
    constexpr std::u16string_view conhost_suffix = u"\\conhost.exe";
    constexpr std::u16string_view system32 = u"\\System32";
#if (_M_X64 || _M_ARM64)
    std::u16string_view system = system32;
#else
    constexpr std::u16string_view sysnative = u"\\SysNative";
    std::u16string_view system = native ? sysnative : system32;
#endif
    std::u16string conhost_path;
    auto max_size = prefix.size() + conhost_suffix.size() + system.size() + MAX_PATH;
    conhost_path.reserve(max_size);
    conhost_path.assign(prefix);
    conhost_path.resize(max_size);
    auto length = ::GetWindowsDirectoryW(reinterpret_cast<wchar_t *>(conhost_path.data() + prefix.size()), MAX_PATH);
    if (length == 0)
        return {};
    conhost_path.resize(prefix.size() + static_cast<std::size_t>(length));
    conhost_path.append(system);
    conhost_path.append(conhost_suffix);
    return conhost_path;
}

std::u16string FindConsoleHostPath()
{
#ifndef USE_INBOX_CONHOST
    const auto module_dir = shell::get_module_dir_path();
    auto module_path = module_dir;
    module_path.append(u"corehost.exe");
    if (shell::file_exists(module_path))
        return module_path;
    module_path.resize(module_dir.size());
    module_path.append(u"OpenConsole.exe");
    if (shell::file_exists(module_path))
        return module_path;
#endif
#if (_M_X64 || _M_ARM64)
    return FindSystemConhostPath(false);
#else
    // check WOW64 exist first
    BOOL wow64;
    if (::IsWow64Process(::GetCurrentProcess(), &wow64) && wow64)
        return FindSystemConhostPath(true);
    return FindSystemConhostPath(false);
#endif
}

std::u16string BuildConhostCommandLine(std::u16string_view conhostPath, COORD size,
                                       win32::handle_view signalPipeConhostSide, win32::handle_view serverHandle,
                                       DWORD dwFlags) noexcept
{
    const char16_t *inheritCursor = (dwFlags & PSEUDOCONSOLE_INHERIT_CURSOR) ? u"--inheritcursor " : u"";
    const char16_t *ambiguousWide = (dwFlags & PSEUDOCONSOLE_AMBIGUOUS_IS_WIDE) ? u"--ambiguousIsWide " : u"";
    const char16_t *textMeasurement = u"";
    switch (dwFlags & PSEUDOCONSOLE_GLYPH_WIDTH__MASK)
    {
    case 0x08:
        textMeasurement = u"--textMeasurement graphemes ";
        break;
    case 0x10:
        textMeasurement = u"--textMeasurement wcswidth ";
        break;
    case 0x18:
        textMeasurement = u"--textMeasurement console ";
        break;
    }

    //   "\"...\""                        2
    //   " --headless"                   13
    //   "--inheritcursor "              17
    //   "--ambiguousIsWide "            19 nullable
    //   "--textMeasurement graphemes "  26 nullable
    //   "--width "     + "32767"         8+5=13
    //   " --height "   + "32767"         9+5=14
    //   " --signal 0x" + "%Ix"          12+16=28
    //   " --server 0x" + "%Ix"          12+16=28
    //   '\0'                             1
    //                                ──────
    //                                 161, up to 168
    constexpr size_t kFixedOverhead = 168;
    std::u16string cmd;
    cmd.reserve(conhostPath.size() + kFixedOverhead);
    cmd.resize(conhostPath.size() + kFixedOverhead);
    int n = std::swprintf(
        reinterpret_cast<wchar_t *>(cmd.data()), cmd.size(),
        L"\"%s\" --headless %s%s%s--width %hd --height %hd --signal 0x%Ix --server 0x%Ix",
        reinterpret_cast<const wchar_t *>(conhostPath.data()), reinterpret_cast<const wchar_t *>(inheritCursor),
        reinterpret_cast<const wchar_t *>(ambiguousWide), reinterpret_cast<const wchar_t *>(textMeasurement), size.X,
        size.Y, reinterpret_cast<std::uintptr_t>(signalPipeConhostSide.get()),
        reinterpret_cast<std::uintptr_t>(serverHandle.get()));
    if (n <= 0)
        return {};
    cmd.resize(static_cast<size_t>(n));
    return cmd;
}
struct pseudo_console
{
    win32::handle hSignal;
    win32::handle hPtyReference;
    win32::handle hConPtyProcess;
};
static_assert(sizeof(::PseudoConsole) == sizeof(pseudo_console));

DWORD OpenConDrvHandles(win32::handle &serverHandle, win32::handle &referenceHandle) noexcept
{
    auto error = OpenConDrvHandle(serverHandle, kConDrvServer, nullptr, TRUE);
    if (error != ERROR_SUCCESS)
    {
        error = EnsureDriverLoaded();
    }
    if (error != ERROR_SUCCESS)
        return error;
    error = OpenConDrvHandle(serverHandle, kConDrvServer, nullptr, TRUE);
    if (error != ERROR_SUCCESS)
        return error;

    error = OpenConDrvHandle(referenceHandle, kConDrvReference, serverHandle, FALSE);
    if (error != ERROR_SUCCESS)
        return error;
    return ERROR_SUCCESS;
}

DWORD CreateSignalPipe(win32::handle &readPipe, win32::handle &writePipe) noexcept
{
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    if (!::CreatePipe(readPipe.put(), writePipe.put(), &sa, 0))
        return ::GetLastError();
    if (!::SetHandleInformation(writePipe.get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
        return ::GetLastError();
    return ERROR_SUCCESS;
}

DWORD BuildStartupInfoEx(HANDLE (&inherited)[kInheritedHandlesCount], win32::proc_thread_attribute_list<1> &attributes,
                         STARTUPINFOEXW &siEx) noexcept
{
    if (!::UpdateProcThreadAttribute(attributes.get(), 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                     kInheritedHandlesCount * sizeof(HANDLE), nullptr, nullptr))
        return ::GetLastError();

    siEx = {};
    siEx.StartupInfo.cb = sizeof(STARTUPINFOEXW);
    siEx.StartupInfo.hStdInput = inherited[1];
    siEx.StartupInfo.hStdOutput = inherited[2];
    siEx.StartupInfo.hStdError = inherited[2];
    siEx.StartupInfo.dwFlags |= STARTF_USESTDHANDLES;
    siEx.lpAttributeList = attributes.get();
    return ERROR_SUCCESS;
}

DWORD CreatePseudoConsoleImpl(HANDLE hToken, COORD size, HANDLE hInput, HANDLE hOutput, DWORD dwFlags,
                              HPCON *phPC) noexcept
{
    if (!phPC || size.X == 0 || size.Y == 0)
        return ERROR_INVALID_PARAMETER;
    *phPC = nullptr;
    if (hToken == INVALID_HANDLE_VALUE)
        hToken = nullptr;

    win32::handle serverHandle;
    win32::handle referenceHandle;
    if (const auto error = OpenConDrvHandles(serverHandle, referenceHandle); error != ERROR_SUCCESS)
        return error;

    win32::handle signalPipeRead, signalPipeWrite;
    if (const auto error = CreateSignalPipe(signalPipeRead, signalPipeWrite); error != ERROR_SUCCESS)
        return error;

    auto conhostPath = FindConsoleHostPath();
    auto cmd = BuildConhostCommandLine(conhostPath, size, signalPipeRead, serverHandle, dwFlags);

    if (cmd.empty())
        return ERROR_BUFFER_OVERFLOW;

    win32::proc_thread_attribute_list<1> attributes;
    STARTUPINFOEXW siEx;
    HANDLE inherited[kInheritedHandlesCount] = {serverHandle.get(), hInput, hOutput, signalPipeRead.get()};
    if (const auto error = BuildStartupInfoEx(inherited, attributes, siEx); error != ERROR_SUCCESS)
        return error;

    win32::process_information pi;
    if (!::CreateProcessAsUserW(hToken, reinterpret_cast<LPCWSTR>(conhostPath.c_str()),
                                reinterpret_cast<LPWSTR>(cmd.data()), nullptr, nullptr, TRUE,
                                EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &siEx.StartupInfo,
                                reinterpret_cast<::PPROCESS_INFORMATION>(&pi)))
        return ::GetLastError();

    auto pPty = std::make_unique<pseudo_console>();
    pPty->hSignal = std::move(signalPipeWrite);
    pPty->hPtyReference = std::move(referenceHandle);
    pPty->hConPtyProcess = std::move(pi.h_process);
    *phPC = reinterpret_cast<HPCON>(pPty.release());
    return ERROR_SUCCESS;
}

DWORD CreatePseudoConsoleAsUserImpl(HANDLE hToken, COORD size, HANDLE hInput, HANDLE hOutput, DWORD dwFlags,
                                    HPCON *phPC) noexcept
{
    if (!phPC)
        return ERROR_INVALID_PARAMETER;
    *phPC = nullptr;
    if (!win32::handle_view(hInput).valid() && !win32::handle_view(hOutput).valid())
        return ERROR_INVALID_PARAMETER;

    win32::handle duplicatedInput;
    win32::handle duplicatedOutput;
    if (!::DuplicateHandle(::GetCurrentProcess(), hInput, ::GetCurrentProcess(), duplicatedInput.put(), 0, TRUE,
                           DUPLICATE_SAME_ACCESS))
        return ::GetLastError();
    if (!::DuplicateHandle(::GetCurrentProcess(), hOutput, ::GetCurrentProcess(), duplicatedOutput.put(), 0, TRUE,
                           DUPLICATE_SAME_ACCESS))
        return ::GetLastError();

    return CreatePseudoConsoleImpl(hToken, size, duplicatedInput.get(), duplicatedOutput.get(), dwFlags, phPC);
}

DWORD ResizePseudoConsoleImpl(HPCON hPC, COORD size) noexcept
{
    if (!hPC || size.X < 0 || size.Y < 0)
        return ERROR_INVALID_PARAMETER;
    auto *p = reinterpret_cast<pseudo_console *>(hPC);
    unsigned short pkt[3] = {PTY_SIGNAL_RESIZE_WINDOW, static_cast<unsigned short>(size.X),
                             static_cast<unsigned short>(size.Y)};
    return ::WriteFile(p->hSignal.get(), pkt, sizeof(pkt), nullptr, nullptr) ? ERROR_SUCCESS : ::GetLastError();
}

DWORD ClearPseudoConsoleImpl(HPCON hPC, BOOL keepCursorRow) noexcept
{
    if (!hPC)
        return ERROR_INVALID_PARAMETER;
    auto *p = reinterpret_cast<pseudo_console *>(hPC);
    unsigned short pkt[2] = {PTY_SIGNAL_CLEAR_WINDOW, static_cast<unsigned short>(keepCursorRow ? 1 : 0)};
    return ::WriteFile(p->hSignal.get(), pkt, sizeof(pkt), nullptr, nullptr) ? ERROR_SUCCESS : ::GetLastError();
}

DWORD ShowHidePseudoConsoleImpl(HPCON hPC, BOOL show) noexcept
{
    if (!hPC)
        return ERROR_INVALID_PARAMETER;
    auto *p = reinterpret_cast<pseudo_console *>(hPC);
    unsigned short pkt[2] = {PTY_SIGNAL_SHOWHIDE_WINDOW, static_cast<unsigned short>(show ? 1 : 0)};
    return ::WriteFile(p->hSignal.get(), pkt, sizeof(pkt), nullptr, nullptr) ? ERROR_SUCCESS : ::GetLastError();
}

DWORD ReparentPseudoConsoleImpl(HPCON hPC, HWND newParent) noexcept
{
    if (!hPC)
        return ERROR_INVALID_PARAMETER;
    auto *p = reinterpret_cast<pseudo_console *>(hPC);
#pragma pack(push, 1)
    struct
    {
        const unsigned short id;
        const std::uint64_t hwnd;
    } data{PTY_SIGNAL_REPARENT_WINDOW, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(newParent))};
#pragma pack(pop)
    return ::WriteFile(p->hSignal.get(), &data, sizeof(data), nullptr, nullptr) ? ERROR_SUCCESS : ::GetLastError();
}

void ClosePseudoConsoleImpl(HPCON hPC) noexcept
{
    if (!hPC)
        return;
    std::unique_ptr<pseudo_console> p(reinterpret_cast<pseudo_console *>(hPC));
}

DWORD ReleasePseudoConsoleImpl(HPCON hPC) noexcept
{
    if (!hPC)
        return ERROR_INVALID_PARAMETER;
    reinterpret_cast<pseudo_console *>(hPC)->hPtyReference.clear();
    return ERROR_SUCCESS;
}

DWORD PackPseudoConsoleImpl(HANDLE hProcess, HANDLE hRef, HANDLE hSignal, HPCON *phPC) noexcept
{
    if (!phPC)
        return ERROR_INVALID_PARAMETER;
    *phPC = nullptr;
    win32::handle processHandle{hProcess};
    win32::handle refHandle{hRef};
    win32::handle signalHandle{hSignal};
    if (!processHandle.valid() || !refHandle.valid() || !signalHandle.valid())
        return ERROR_INVALID_PARAMETER;

    auto pPty = std::make_unique<pseudo_console>();
    pPty->hConPtyProcess = std::move(processHandle);
    pPty->hPtyReference = std::move(refHandle);
    pPty->hSignal = std::move(signalHandle);
    *phPC = reinterpret_cast<HPCON>(pPty.release());
    return ERROR_SUCCESS;
}

} // namespace console

extern "C"
{

    HRESULT WINAPI ConptyCreatePseudoConsole(COORD size, HANDLE hInput, HANDLE hOutput, DWORD dwFlags, HPCON *phPC)
    {
        return HRESULT_FROM_WIN32(
            console::CreatePseudoConsoleAsUserImpl(nullptr, size, hInput, hOutput, dwFlags, phPC));
    }

    HRESULT WINAPI ConptyCreatePseudoConsoleAsUser(HANDLE hToken, COORD size, HANDLE hInput, HANDLE hOutput,
                                                   DWORD dwFlags, HPCON *phPC)
    {
        return HRESULT_FROM_WIN32(console::CreatePseudoConsoleAsUserImpl(hToken, size, hInput, hOutput, dwFlags, phPC));
    }

    HRESULT WINAPI ConptyResizePseudoConsole(HPCON hPC, COORD size)
    {
        return HRESULT_FROM_WIN32(console::ResizePseudoConsoleImpl(hPC, size));
    }

    HRESULT WINAPI ConptyClearPseudoConsole(HPCON hPC, BOOL keepCursorRow)
    {
        return HRESULT_FROM_WIN32(console::ClearPseudoConsoleImpl(hPC, keepCursorRow));
    }

    HRESULT WINAPI ConptyShowHidePseudoConsole(HPCON hPC, BOOL show)
    {
        return HRESULT_FROM_WIN32(console::ShowHidePseudoConsoleImpl(hPC, show));
    }

    HRESULT WINAPI ConptyReparentPseudoConsole(HPCON hPC, HWND newParent)
    {
        return HRESULT_FROM_WIN32(console::ReparentPseudoConsoleImpl(hPC, newParent));
    }

    VOID WINAPI ConptyClosePseudoConsole(HPCON hPC)
    {
        console::ClosePseudoConsoleImpl(hPC);
    }

    HRESULT WINAPI ConptyReleasePseudoConsole(HPCON hPC)
    {
        return HRESULT_FROM_WIN32(console::ReleasePseudoConsoleImpl(hPC));
    }

    HRESULT WINAPI ConptyPackPseudoConsole(HANDLE hProcess, HANDLE hRef, HANDLE hSignal, HPCON *phPC)
    {
        return HRESULT_FROM_WIN32(console::PackPseudoConsoleImpl(hProcess, hRef, hSignal, phPC));
    }
}
#endif // LIBCONPTY_IMPLEMENTATION

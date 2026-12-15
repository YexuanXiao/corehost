#pragma once

#include "shell/shell.hpp"
#include "utility/notification.hpp"
#include "win32/registry_key.hpp"
#include "win32/string.hpp"

#include <string>
#include <appmodel.h>

namespace corehost::cli
{

[[nodiscard]] bool is_packaged() noexcept
{
    UINT32 length = 0;
    return ::GetCurrentPackageFullName(&length, nullptr) != APPMODEL_ERROR_NO_PACKAGE;
}

inline constexpr win32::u16cstring_view startup_key_path = u"Console\\%%Startup";
// 与 common/com/clsid.hpp 的 corehost_console 同源（COREHOST_CLSID_CONSOLE）。
inline constexpr win32::u16cstring_view package_clsid = u"{" COREHOST_CLSID_CONSOLE_STR "}";
inline constexpr win32::u16cstring_view delegation_console_value = u"DelegationConsole";
inline constexpr win32::u16cstring_view delegation_terminal_value = u"DelegationTerminal";

void send_not_packaged() noexcept
{
    notification::send(u"CoreHost is not installed as a package",
                       u"Setting CoreHost as the default console requires the CoreHost MSIX package. Install the "
                       u"package and try again.");
}

// Applies the requested default-terminal change: both delegation values are
// written (without saving backups) together with the HKCU COM server
// registration, and unregistration removes only those two delegation values.
inline void set_default_terminal(bool register_default, bool unregister_default)
{
    if (!is_packaged())
    {
        return send_not_packaged();
    }

    if (register_default)
    {
        const win32::registry_key startup{win32::create_noexcept, win32::predefined_key::hkcu, startup_key_path,
                                          KEY_WRITE};
        ::RegSetValueExW(startup.get(), reinterpret_cast<const wchar_t *>(delegation_console_value.data()), 0, REG_SZ,
                         reinterpret_cast<const BYTE *>(package_clsid.data()),
                         static_cast<DWORD>((package_clsid.size() + 1) * sizeof(char16_t)));
        ::RegSetValueExW(startup.get(), reinterpret_cast<const wchar_t *>(delegation_terminal_value.data()), 0, REG_SZ,
                         reinterpret_cast<const BYTE *>(package_clsid.data()),
                         static_cast<DWORD>((package_clsid.size() + 1) * sizeof(char16_t)));

        std::u16string clsid_root = u"Software\\Classes\\CLSID\\";
        clsid_root.append(package_clsid.data(), package_clsid.size());

        const win32::registry_key clsid{win32::create_noexcept, win32::predefined_key::hkcu,
                                        win32::u16cstring_view{clsid_root.data(), clsid_root.size()}, KEY_ALL_ACCESS};
        constexpr auto server_name = u"CoreHost Console Handoff Server";
        ::RegSetValueExW(clsid.get(), nullptr, 0, REG_SZ, reinterpret_cast<const BYTE *>(server_name),
                         sizeof(server_name));

        const win32::registry_key local_server{win32::create_noexcept, clsid, u"LocalServer32", KEY_WRITE};

        const auto module_path = shell::get_module_path();
        std::u16string command;
        command.reserve(module_path.size() + 12);
        command.push_back(u'"');
        command.append(module_path);
        command.append(u"\" -ForceNoHandoff");
        ::RegSetValueExW(local_server.get(), nullptr, 0, REG_SZ, reinterpret_cast<const BYTE *>(command.data()),
                         static_cast<DWORD>((command.size() + 1) * sizeof(char16_t)));
    }
    else if (unregister_default)
    {
        const win32::registry_key startup{win32::open_noexcept, win32::predefined_key::hkcu, startup_key_path,
                                          KEY_SET_VALUE};
        ::RegDeleteValueW(startup.get(), reinterpret_cast<const wchar_t *>(delegation_console_value.data()));
        ::RegDeleteValueW(startup.get(), reinterpret_cast<const wchar_t *>(delegation_terminal_value.data()));
    }
}

} // namespace corehost::cli

#pragma once

#include "shell/shell.hpp"
#include "utility/notification.hpp"
#include "win32/registry_key.hpp"
#include "win32/string.hpp"

#include <Windows.h>
#include <appmodel.h>

#include <string>
#include <string_view>
#include <utility>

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
inline constexpr win32::u16cstring_view proxy_clsid = u"{" COREHOST_CLSID_PROXY_STR "}";
inline constexpr win32::u16cstring_view iconsole_handoff_iid = u"{E686C757-9A35-4A1C-B3CE-0BCC8B5C69F4}";
inline constexpr win32::u16cstring_view iterminal_handoff3_iid = u"{6F23DA90-15C5-4203-9DB0-64E73F1B1B00}";
inline constexpr win32::u16cstring_view idefault_terminal_marker_iid = u"{746E6BC0-AB05-4E38-AB14-71E86763141F}";
inline constexpr win32::u16cstring_view delegation_console_value = u"DelegationConsole";
inline constexpr win32::u16cstring_view delegation_terminal_value = u"DelegationTerminal";

void send_not_packaged() noexcept
{
    notification::send(u"CoreHost is not installed as a package",
                       u"Setting CoreHost as the default console requires the CoreHost MSIX package. Install the "
                       u"package and try again.");
}

inline void set_value(const win32::registry_key &key, const wchar_t *name, std::u16string_view value) noexcept
{
    if (!key.valid())
    {
        return;
    }
    (void)::RegSetValueExW(key.get(), name, 0, REG_SZ, reinterpret_cast<const BYTE *>(value.data()),
                           static_cast<DWORD>((value.size() + 1) * sizeof(char16_t)));
}

inline void delete_key(const win32::registry_key &parent, win32::u16cstring_view name) noexcept
{
    if (parent.valid())
    {
        (void)::RegDeleteKeyW(parent.get(), reinterpret_cast<const wchar_t *>(name.c_str()));
    }
}

inline void register_com_server(std::u16string_view module_path)
{
    const win32::registry_key clsid_root{win32::create_noexcept, win32::predefined_key::hkcu,
                                         u"Software\\Classes\\CLSID"};
    const win32::registry_key clsid{win32::create_noexcept, clsid_root, package_clsid};
    set_value(clsid, nullptr, u"CoreHost default console");

    std::u16string command;
    command.reserve(module_path.size() + 12);
    command.push_back(u'"');
    command.append(module_path.data(), module_path.size());
    command.append(u"\" --window");
    const win32::registry_key local_server{win32::create_noexcept, clsid, u"LocalServer32"};
    set_value(local_server, nullptr, command);
}

inline void register_proxy_stub(std::u16string_view module_directory)
{
    const win32::registry_key clsid_root{win32::create_noexcept, win32::predefined_key::hkcu,
                                         u"Software\\Classes\\CLSID"};
    const win32::registry_key clsid{win32::create_noexcept, clsid_root, proxy_clsid};
    set_value(clsid, nullptr, u"OpenConsoleHandoffProxy");

    const win32::registry_key inproc{win32::create_noexcept, clsid, u"InprocServer32"};
    std::u16string proxy_path{module_directory};
    proxy_path.append(u"OpenConsoleProxy.dll");
    set_value(inproc, nullptr, proxy_path);
    set_value(inproc, L"ThreadingModel", u"Both");
}

inline void register_interface(win32::u16cstring_view iid, std::u16string_view display_name)
{
    const win32::registry_key interface_root{win32::create_noexcept, win32::predefined_key::hkcu,
                                             u"Software\\Classes\\Interface"};
    const win32::registry_key interface_key{win32::create_noexcept, interface_root, iid};
    set_value(interface_key, nullptr, display_name);

    const win32::registry_key proxy32{win32::create_noexcept, interface_key, u"ProxyStubClsid32"};
    set_value(proxy32, nullptr, proxy_clsid);
}
inline void register_package_entries()
{
    const auto module_path = shell::get_module_path();
    const auto module_directory = shell::get_module_dir_path();

    register_com_server(module_path);
    register_proxy_stub(module_directory);
    register_interface(iconsole_handoff_iid, u"IConsoleHandoff");
    register_interface(iterminal_handoff3_iid, u"ITerminalHandoff3");
    register_interface(idefault_terminal_marker_iid, u"IDefaultTerminalMarker");
}

inline void unregister_package_entries()
{
    const win32::registry_key classes{win32::open_noexcept, win32::predefined_key::hkcu, u"Software\\Classes"};
    const win32::registry_key clsid_root{win32::open_noexcept, classes, u"CLSID"};
    const win32::registry_key package{win32::open_noexcept, clsid_root, package_clsid};
    delete_key(package, u"LocalServer32");
    delete_key(clsid_root, package_clsid);

    const win32::registry_key proxy{win32::open_noexcept, clsid_root, proxy_clsid};
    delete_key(proxy, u"InprocServer32");
    delete_key(clsid_root, proxy_clsid);

    const win32::registry_key interface_root{win32::open_noexcept, classes, u"Interface"};
    for (const auto iid : {iconsole_handoff_iid, iterminal_handoff3_iid, idefault_terminal_marker_iid})
    {
        const win32::registry_key interface_key{win32::open_noexcept, interface_root, iid};
        delete_key(interface_key, u"ProxyStubClsid32");
        delete_key(interface_root, iid);
    }
}

// Mirrors the registry-visible portion of Package.appxmanifest.in: delegation
// values, COM server, proxy/stub, and interfaces. Package identity,
// capabilities, app-extension declarations, visual resources, and the shell
// extension are intentionally not registered here.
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
        set_value(startup, reinterpret_cast<const wchar_t *>(delegation_console_value.data()), package_clsid);
        set_value(startup, reinterpret_cast<const wchar_t *>(delegation_terminal_value.data()), package_clsid);
        register_package_entries();
    }
    else if (unregister_default)
    {
        const win32::registry_key startup{win32::open_noexcept, win32::predefined_key::hkcu, startup_key_path,
                                          KEY_SET_VALUE};
        (void)::RegDeleteValueW(startup.get(), reinterpret_cast<const wchar_t *>(delegation_console_value.data()));
        (void)::RegDeleteValueW(startup.get(), reinterpret_cast<const wchar_t *>(delegation_terminal_value.data()));
        unregister_package_entries();
    }
}

} // namespace corehost::cli

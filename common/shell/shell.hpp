#pragma once

#include <windows.h>
#include <shlobj.h>

#include <string>
#include <string_view>

#include "utility/abi_string.hpp"
#include "win32/string.hpp"

namespace shell
{
enum class shell_kind
{
    other,
    pwsh,
};

struct get_shell_result
{
    win32::u16cstring_view name;
    std::u16string path;
    shell_kind kind{shell_kind::other};
};

namespace details
{
// 保证路径结尾不包含反斜线
class known_folder_path
{
    PWSTR m_path = nullptr;
    size_t m_size = 0;

  public:
    explicit known_folder_path(REFKNOWNFOLDERID rfid) noexcept
    {
        if (SUCCEEDED(::SHGetKnownFolderPath(rfid, 0, nullptr, &m_path)))
            m_size = wcslen(m_path);
    }

    ~known_folder_path() noexcept
    {
        if (m_path)
            ::CoTaskMemFree(m_path);
    }

    known_folder_path(const known_folder_path &) = delete;
    known_folder_path &operator=(const known_folder_path &) = delete;

    const wchar_t *c_str() const noexcept
    {
        return m_path;
    }

    // 不复制内容的 NUL 结尾 view；生命周期与 known_folder_path 相同。
    [[nodiscard]] win32::u16cstring_view view() const noexcept
    {
        if (m_path == nullptr)
            return {};
        return win32::u16cstring_view{reinterpret_cast<const char16_t *>(m_path), m_size};
    }

    size_t size() const noexcept
    {
        return m_size;
    }

    bool empty() const noexcept
    {
        return m_path == nullptr;
    }
};
} // namespace details

// Windows 商店应用的别名是一种特殊的重解析点
inline bool file_exists(win32::u16cstring_view file_path) noexcept
{
    HANDLE hFile = ::CreateFileW(corehost::utility::as_win32_c_str(file_path), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                 OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (hFile != INVALID_HANDLE_VALUE)
    {
        ::CloseHandle(hFile);
        return true;
    }
    return false;
}

inline get_shell_result get_shell() noexcept
{
    constexpr std::u16string_view prefix = u"\\\\?\\";
    // 直接假定存在pwsh别名，因此不需要判断是否安装了包
    constexpr std::u16string_view pwsh_suffix = u"\\Microsoft\\WindowsApps\\pwsh.exe";
    constexpr std::u16string_view powershell_suffix = u"\\WindowsPowerShell\\v1.0\\powershell.exe";
    constexpr std::u16string_view cmd_exe_suffix = u"\\cmd.exe";

    details::known_folder_path local_app_data(FOLDERID_LocalAppData);
    if (!local_app_data.empty())
    {
        const auto folder = local_app_data.view();
        std::u16string pwsh_path;
        pwsh_path.reserve(prefix.size() + folder.size() + pwsh_suffix.size());
        pwsh_path.append(prefix);
        pwsh_path.append(folder.data(), folder.size());
        pwsh_path.append(pwsh_suffix);

        if (file_exists(pwsh_path))
            return {u"PowerShell", std::move(pwsh_path), shell_kind::pwsh};
    }

    details::known_folder_path system_dir(FOLDERID_System);
    if (system_dir.empty())
        return {};

    // 使用 \\?\ 前缀的绝对路径启动 Windows PowerShell 会导致 Windows PowerShell 崩溃，
    // 所以 powershell/cmd 不加 prefix。
    const auto system_folder = system_dir.view();
    std::u16string powershell_path;
    powershell_path.reserve(system_folder.size() + powershell_suffix.size());
    powershell_path.append(system_folder.data(), system_folder.size());
    powershell_path.append(powershell_suffix);
    if (file_exists(powershell_path))
        return {u"Windows PowerShell 5.1", std::move(powershell_path)};

    std::u16string cmd_path;
    cmd_path.reserve(system_folder.size() + cmd_exe_suffix.size());
    cmd_path.append(system_folder.data(), system_folder.size());
    cmd_path.append(cmd_exe_suffix);
    return {u"cmd", std::move(cmd_path)};
}

inline std::u16string get_module_path(HMODULE module) noexcept
{
    std::u16string buffer;
    buffer.resize_and_overwrite(32768, [module](char16_t *data, size_t capacity) noexcept {
        const auto length =
            ::GetModuleFileNameW(module, reinterpret_cast<wchar_t *>(data), static_cast<DWORD>(capacity));
        return static_cast<size_t>(length);
    });
    return buffer;
}

inline std::u16string get_module_path() noexcept
{
    return get_module_path(nullptr);
}

inline std::u16string get_module_dir_path() noexcept
{
    std::u16string module_path = get_module_path();

    if (module_path.empty())
        return {};

    auto it = module_path.end();
    while (it != module_path.begin())
    {
        --it;
        if (*it == u'\\')
            break;
    }

    size_t dir_length = static_cast<size_t>(it - module_path.begin()) + 1;
    module_path.resize(dir_length);
    return module_path;
}
} // namespace shell
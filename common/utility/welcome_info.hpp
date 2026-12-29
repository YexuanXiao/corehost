#pragma once

#include "win32/registry_key.hpp"

namespace welcome_info
{

inline constexpr win32::u16cstring_view registry_path = u"Software\\CoreHost";
inline constexpr win32::u16cstring_view disabled_value = u"DisableWelcomeInfo";

[[nodiscard]] inline bool disabled() noexcept
{
    const win32::registry_key key{win32::open_noexcept, win32::predefined_key::hkcu, registry_path, KEY_READ};
    DWORD value{};
    DWORD type{};
    DWORD size = sizeof(value);
    return ::RegQueryValueExW(key.get(), reinterpret_cast<const wchar_t *>(disabled_value.data()), nullptr, &type,
                              reinterpret_cast<BYTE *>(&value), &size) == ERROR_SUCCESS &&
           type == REG_DWORD && value == 1;
}

inline void disable()
{
    auto key = win32::registry_key{win32::create_allow_exist, win32::predefined_key::hkcu, registry_path, KEY_WRITE};
    constexpr DWORD value = 1;
    const auto result = ::RegSetValueExW(key.get(), reinterpret_cast<const wchar_t *>(disabled_value.data()), 0,
                                         REG_DWORD, reinterpret_cast<const BYTE *>(&value), sizeof(value));
    if (result != ERROR_SUCCESS)
    {
        throw static_cast<win32::error>(result);
    }
}

} // namespace welcome_info

#pragma once

#include <Windows.h>

#include "utility/log.hpp"

namespace corehost::cli
{

// Optional startup debugging aid. The delay is read once from the per-user
// CoreHost key; the registry API enforces the DWORD type.
inline void apply_startup_debug_delay() noexcept
{
    DWORD delay_ms = 0;
    DWORD size = sizeof(delay_ms);
    const auto result = ::RegGetValueW(HKEY_CURRENT_USER, L"Software\\CoreHost", L"StartupDebugDelayTimeout",
                                       RRF_RT_REG_DWORD, nullptr, &delay_ms, &size);
    if (result != ERROR_SUCCESS)
    {
        LOG("startup debug delay read failed: %ld", result);
        return;
    }

    LOG("startup debug delay %lu ms", delay_ms);
    ::Sleep(delay_ms);
}

} // namespace corehost::cli

#pragma once

#include <Windows.h>

#include <string>

// 测试用控制事件客户端与测试可执行文件放在同一输出目录。
inline std::u16string control_event_client_path()
{
    std::wstring path(MAX_PATH, L'\0');
    for (;;)
    {
        const auto length = ::GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0)
        {
            return {};
        }
        if (length < path.size())
        {
            path.resize(length);
            break;
        }
        path.resize(path.size() * 2);
    }
    const auto separator = path.find_last_of(L"\\/");
    if (separator == std::wstring::npos)
    {
        return {};
    }
    path.resize(separator + 1);
    path += L"test_control_event_client.exe";
    return std::u16string{path.begin(), path.end()};
}

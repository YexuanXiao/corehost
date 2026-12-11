#include "temp_path.hpp"

#include <windows.h>

namespace utility
{

std::u16string temp_directory() noexcept
{
    std::u16string path(MAX_PATH, u'\0');

    // GetTempPathW is intentional here. CoreHost only writes diagnostic files,
    // so it does not need GetTempPath2W's protected-location behavior.
    DWORD len = ::GetTempPathW(static_cast<DWORD>(path.size()), reinterpret_cast<wchar_t *>(path.data()));
    if (len == 0)
        return {};

    if (len > path.size())
    {
        path.resize(len);
        len = ::GetTempPathW(static_cast<DWORD>(path.size()), reinterpret_cast<wchar_t *>(path.data()));
    }

    if (len == 0 || len > path.size())
        return {};

    path.resize(len);
    if (!path.empty() && path.back() != u'\\' && path.back() != u'/')
        path.push_back(u'\\');
    return path;
}

} // namespace utility
#pragma once

#include <Windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

namespace corehost::window
{
// Owns the fixed key-info table used to pair translated WM_CHAR messages with
// the virtual key/scan code of the message consumed by TranslateMessageEx.
class window_key_info_table
{
  public:
    void store(const MSG &message) noexcept
    {
        for (auto &info : entries_)
        {
            if (info.window == nullptr || info.window == message.hwnd)
            {
                info.window = message.hwnd;
                info.virtual_key = static_cast<std::uint16_t>(message.wParam);
                info.scan_code = static_cast<std::uint16_t>(HIWORD(message.lParam));
                return;
            }
        }
    }

    [[nodiscard]] std::optional<std::pair<std::uint16_t, std::uint16_t>> retrieve(HWND window, bool release) noexcept
    {
        for (auto &info : entries_)
        {
            if (info.window == window)
            {
                const auto result = std::pair{info.virtual_key, info.scan_code};
                if (release)
                {
                    info.window = nullptr;
                }
                return result;
            }
        }
        return std::nullopt;
    }

  private:
    struct entry
    {
        HWND window{};
        std::uint16_t virtual_key{};
        std::uint16_t scan_code{};
    };

    static constexpr std::size_t max_entries = 32;
    std::array<entry, max_entries> entries_{};
};
} // namespace corehost::window

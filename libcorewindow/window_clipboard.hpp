#pragma once

#include "clipboard.hpp"

#include "libconfig/config.hpp"

#include <Windows.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace corehost::window
{

// Clipboard policy module. Callers provide selection text / destination cell
// budget; this module never touches console state or its lock.
class window_clipboard
{
  public:
    explicit window_clipboard(const config::corehost_config &config) noexcept : config_{config.clipboard}
    {
    }

    [[nodiscard]] bool copy_text(HWND owner, std::u16string_view text) const
    {
        if (!clipboard_write_allowed(config_) || text.empty())
        {
            return false;
        }

        clipboard board{owner};
        return board.write_text(text);
    }

    [[nodiscard]] std::optional<std::u16string> read_text(HWND owner, std::size_t cells, bool bracketed) const
    {
        if (!clipboard_read_allowed(config_))
        {
            return std::nullopt;
        }

        clipboard board{owner};
        auto data = board.read_text();
        if (!data || !data->valid())
        {
            return std::nullopt;
        }

        const auto view = data->view();
        if (!clipboard_paste_fits(config_, view.size() * sizeof(char16_t), cells))
        {
            return std::nullopt;
        }

        const bool wrap = bracketed && config_.bracketed_paste;
        std::u16string result;
        result.reserve(view.size() + (wrap ? 12 : 0));
        if (wrap)
        {
            result.append(u"\x1b[200~");
        }

        bool previous_was_cr = false;
        for (const auto value : view)
        {
            auto character = value;
            if (wrap && character == u'\x1b')
            {
                continue;
            }
            if (character == u'\n')
            {
                if (previous_was_cr)
                {
                    previous_was_cr = false;
                    continue;
                }
                character = u'\r';
            }
            previous_was_cr = character == u'\r';
            result.push_back(character);
        }

        if (wrap)
        {
            result.append(u"\x1b[201~");
        }
        return result;
    }

  private:
    const config::clipboard_config &config_;
};

} // namespace corehost::window
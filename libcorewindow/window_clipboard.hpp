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
    explicit window_clipboard(const config::corehost_config &config) noexcept : config_{config}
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

    [[nodiscard]] bool clear_text(HWND owner) const
    {
        if (!clipboard_write_allowed(config_))
        {
            return false;
        }

        clipboard board{owner};
        return board.opened() && ::EmptyClipboard() != FALSE;
    }

    [[nodiscard]] std::optional<std::u16string> read_text_for_clipboard_query(HWND owner) const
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
        return std::u16string{data->view()};
    }

    [[nodiscard]] std::optional<std::u16string> read_text(HWND owner, std::size_t cells) const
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

        return std::u16string{view};
    }

    // Applies the paste-stream transformation. bracketed must already combine
    // VT input and mode 2004; the user cli config can still disable wrapping.
    [[nodiscard]] std::u16string format_paste(std::u16string_view text, bool bracketed, bool vt_input) const
    {
        const bool wrap = bracketed && config_.clipboard.bracketed_paste;
        std::u16string result;
        result.reserve(text.size() + (wrap ? 12 : 0));
        if (wrap)
        {
            result.append(u"\x1b[200~");
        }

        for (std::size_t i = 0; i != text.size(); ++i)
        {
            auto character = text[i];
            if (wrap && character == u'\x1b')
            {
                continue;
            }
            if (character == u'\n' && i != 0 && text[i - 1] == u'\r')
            {
                continue;
            }
            if (vt_input && character == u'\n')
            {
                character = u'\r';
            }
            result.push_back(character);
        }

        if (wrap)
        {
            result.append(u"\x1b[201~");
        }
        return result;
    }

  private:
    const config::corehost_config &config_;
};

} // namespace corehost::window
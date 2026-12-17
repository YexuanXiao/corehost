#pragma once

#include "utility/raw_buffer.hpp"

#include <cstdint>
#include <string_view>

namespace corehost::window
{
// Owns the UI-side IME composition input snapshot and its generation. The app
// updates this state on window input; the renderer provider reads the snapshot
// and generation without retaining a reference to the app.
class window_composition_input_state
{
  public:
    void clear() noexcept
    {
        text_.clear();
        ++generation_;
    }

    void assign(std::u16string_view text)
    {
        text_.assign_range(text);
        ++generation_;
    }

    [[nodiscard]] std::u16string_view text() const noexcept
    {
        return {text_.data(), text_.size()};
    }

    [[nodiscard]] std::uint64_t generation() const noexcept
    {
        return generation_;
    }

  private:
    utility::raw_u16buffer text_;
    std::uint64_t generation_{};
};
} // namespace corehost::window

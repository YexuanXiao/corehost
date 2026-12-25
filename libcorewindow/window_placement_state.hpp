#pragma once

#include "window_launch_options.hpp"
#include "win32/string.hpp"

#include <Windows.h>

#include <algorithm>
#include <string>
#include <string_view>

namespace corehost::window
{
// Owns the initial window placement inputs and the minimum track-size limits
// published to the window procedure.
class window_placement_state
{
  public:
    explicit window_placement_state(window_launch_options launch) noexcept : launch_{launch}
    {
    }

    void set_initial_size(SIZE size) noexcept
    {
        initial_size_ = size;
    }

    void set_initial_title(win32::u16cstring_view title)
    {
        initial_title_storage_.assign(title.data(), title.size());
        initial_title_ = win32::u16cstring_view{initial_title_storage_.c_str(), initial_title_storage_.size()};
    }

    void set_minimum_track_size(int width, int height) noexcept
    {
        minimum_track_width_ = std::max(width, 0);
        minimum_track_height_ = std::max(height, 0);
    }

    [[nodiscard]] SIZE initial_size() const noexcept
    {
        return initial_size_;
    }

    [[nodiscard]] const window_launch_options &launch() const noexcept
    {
        return launch_;
    }

    [[nodiscard]] bool has_initial_title() const noexcept
    {
        return !initial_title_.empty();
    }

    [[nodiscard]] win32::u16cstring_view initial_title() const noexcept
    {
        return initial_title_;
    }

    [[nodiscard]] int minimum_track_width() const noexcept
    {
        return minimum_track_width_;
    }

    [[nodiscard]] int minimum_track_height() const noexcept
    {
        return minimum_track_height_;
    }

  private:
    window_launch_options launch_;
    SIZE initial_size_{};
    std::u16string initial_title_storage_;
    win32::u16cstring_view initial_title_;
    int minimum_track_width_{};
    int minimum_track_height_{};
};
} // namespace corehost::window

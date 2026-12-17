#pragma once

#include "renderer_frame_state.hpp"
#include "renderer_content_window.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace corehost::window
{
// Owns the existing selection repaint scratch containers. It computes dirty
// rows for the worker but never writes content damage itself.
class renderer_selection_state
{
  public:
    void clear() noexcept
    {
        dirty_rows_.clear();
        marked_.clear();
    }

    void update_on_frame(const renderer_frame_state &frame_state, const renderer_content_window &window,
                         bool selection_changed)
    {
        if (!selection_changed)
        {
            return;
        }
        const auto rows = window.window_rows();
        dirty_rows_.clear();
        marked_.assign(rows, 0);
        mark_selection_rows(frame_state.previous_selection(), window);
        mark_selection_rows(frame_state.selection(), window);
    }

    [[nodiscard]] std::span<const interop::row_count> dirty_rows() const noexcept
    {
        return dirty_rows_;
    }

  private:
    void mark_selection_rows(const corehost::console::selection_range &selection, const renderer_content_window &window)
    {
        if (!selection.active)
        {
            return;
        }
        const auto top = std::min(selection.anchor_y, selection.caret_y);
        const auto bottom = std::max(selection.anchor_y, selection.caret_y);
        const auto rows = window.window_rows();
        const auto window_top = window.window_top();
        const auto start_slot = window.start_slot();
        for (interop::row_count y = 0; y < rows; ++y)
        {
            const auto virtual_row = window_top + ((y + rows - start_slot) % rows);
            if (virtual_row < top || virtual_row > bottom || marked_[y])
            {
                continue;
            }
            marked_[y] = 1;
            dirty_rows_.push_back(interop::to_row_count(y));
        }
    }

    std::vector<interop::row_count> dirty_rows_;
    std::vector<std::uint8_t> marked_;
};
} // namespace corehost::window

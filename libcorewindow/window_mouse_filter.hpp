#pragma once

#include "libconsole/mouse_input.hpp"
#include "libconsolestate/private_mode.hpp"

#include <cstdint>

namespace corehost::window
{

// Suppresses repeated mouse-move reports for the same cell while the console
// mouse-tracking mode is active. The tracking generation belongs to console_state;
// callers pass its current value so this module never caches another owner's state.
class window_mouse_filter
{
  public:
    [[nodiscard]] bool suppresses(const console::mouse_input_event &input, console::mouse_tracking_mode tracking,
                                  std::uint32_t tracking_generation) noexcept
    {
        if (input.action != console::mouse_action::move ||
            (tracking != console::mouse_tracking_mode::button_event && tracking != console::mouse_tracking_mode::any))
        {
            return false;
        }
        sync(tracking_generation);
        return last_was_move_ && last_cell_x_ == input.x && last_cell_y_ == input.y;
    }

    void note(const console::mouse_input_event &input, console::mouse_tracking_mode tracking,
              std::uint32_t tracking_generation) noexcept
    {
        if (tracking != console::mouse_tracking_mode::button_event && tracking != console::mouse_tracking_mode::any)
        {
            return;
        }
        sync(tracking_generation);
        last_cell_x_ = input.x;
        last_cell_y_ = input.y;
        last_was_move_ = input.action == console::mouse_action::move;
    }

  private:
    void sync(std::uint32_t generation) noexcept
    {
        if (generation == generation_)
        {
            return;
        }
        generation_ = generation;
        last_cell_x_ = -1;
        last_cell_y_ = -1;
        last_was_move_ = false;
    }

    std::uint32_t generation_{};
    std::int32_t last_cell_x_{-1};
    std::int32_t last_cell_y_{-1};
    bool last_was_move_{};
};

} // namespace corehost::window

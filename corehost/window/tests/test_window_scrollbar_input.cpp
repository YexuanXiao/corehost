#include "window_scrollbar_input_state.hpp"

#include <cstdio>

namespace
{
int failures = 0;

void check(bool condition, const char *what)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}
} // namespace

int main()
{
    using corehost::window::window_scrollbar_input_state;

    window_scrollbar_input_state scrollbar;
    check(!scrollbar.hovered() && !scrollbar.focused() && !scrollbar.dragging(), "initial state is idle");
    check(!scrollbar.update_hover(0, false, 100.0f, 50.0f, 95.0f, 10.0f), "no history has no hover");
    check(scrollbar.update_hover(10, false, 100.0f, 50.0f, 95.0f, 10.0f) && scrollbar.hovered(),
          "history hover is reported");
    check(scrollbar.update_hover(10, true, 100.0f, 50.0f, 95.0f, 10.0f) && !scrollbar.hovered(),
          "alternate screen clears hover");
    check(!scrollbar.update_hover(10, false, 100.0f, 50.0f, 10.0f, 10.0f) && !scrollbar.hovered(),
          "left of the scrollbar has no hover");

    scrollbar.set_focused(true);
    scrollbar.start_drag(20.0f);
    check(scrollbar.focused() && scrollbar.dragging(), "thumb press starts drag");
    check(scrollbar.drag_delta(12.5f) == 7.5f, "drag delta is measured from the previous position");
    check(scrollbar.drag_delta(15.0f) == -2.5f, "drag delta updates the previous position");
    check(scrollbar.update_hover(10, false, 100.0f, 50.0f, 10.0f, 10.0f) && scrollbar.hovered(),
          "dragging keeps hover");
    check(scrollbar.clear() && !scrollbar.hovered() && !scrollbar.focused() && !scrollbar.dragging(),
          "clear reports the active drag and resets state");

    scrollbar.set_focused(true);
    scrollbar.clear_focus_and_drag();
    check(!scrollbar.focused(), "focus loss clears focus");

    check(!scrollbar.update_alternate(false), "initial alternate state is unchanged");
    check(scrollbar.update_alternate(true) && !scrollbar.update_alternate(true),
          "alternate transition is reported once");
    check(scrollbar.update_alternate(false) && !scrollbar.update_alternate(false),
          "leaving alternate is reported once");

    scrollbar.set_focused(true);
    check(scrollbar.key_action_for(VK_UP, false, false, 10, false) == window_scrollbar_input_state::key_action::line_up,
          "up key scrolls one line");
    check(scrollbar.key_action_for(VK_NEXT, false, false, 10, false) ==
              window_scrollbar_input_state::key_action::page_down,
          "next key scrolls one page");
    check(scrollbar.key_action_for(VK_HOME, false, false, 10, false) == window_scrollbar_input_state::key_action::home,
          "home key reports the history top");
    check(scrollbar.key_action_for(VK_UP, true, false, 10, false) == window_scrollbar_input_state::key_action::none,
          "modified keys are not scrollbar keys");
    check(scrollbar.key_action_for(VK_UP, false, false, 0, false) == window_scrollbar_input_state::key_action::none,
          "empty history disables scrollbar keys");
    check(scrollbar.key_action_for(VK_UP, false, false, 10, true) == window_scrollbar_input_state::key_action::none,
          "alternate screen disables scrollbar keys");
    scrollbar.set_focused(false);
    check(scrollbar.key_action_for(VK_UP, false, false, 10, false) == window_scrollbar_input_state::key_action::none,
          "unfocused scrollbar ignores scrollbar keys");

    scrollbar.set_focused(true);
    check(scrollbar.press(corehost::scrollbar::hit_target::thumb, false, 30.0f) ==
                  window_scrollbar_input_state::press_action::drag &&
              scrollbar.dragging(),
          "thumb press starts drag");
    check(scrollbar.press(corehost::scrollbar::hit_target::arrow_up, false, 0.0f) ==
              window_scrollbar_input_state::press_action::line_up,
          "up arrow press scrolls a line");
    check(scrollbar.press(corehost::scrollbar::hit_target::arrow_down, false, 0.0f) ==
              window_scrollbar_input_state::press_action::line_down,
          "down arrow press scrolls a line");
    check(scrollbar.press(corehost::scrollbar::hit_target::above_thumb, false, 0.0f) ==
              window_scrollbar_input_state::press_action::page_up,
          "track above thumb scrolls a page");
    check(scrollbar.press(corehost::scrollbar::hit_target::below_thumb, false, 0.0f) ==
              window_scrollbar_input_state::press_action::page_down,
          "track below thumb scrolls a page");
    check(scrollbar.press(corehost::scrollbar::hit_target::below_thumb, true, 0.0f) ==
              window_scrollbar_input_state::press_action::track_jump,
          "shift track press jumps");
    check(scrollbar.press(corehost::scrollbar::hit_target::none, false, 0.0f) ==
                  window_scrollbar_input_state::press_action::none &&
              !scrollbar.focused() && !scrollbar.dragging(),
          "outside press clears scrollbar interaction");

    if (failures != 0)
    {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("window scrollbar input test passed\n");
    return 0;
}

#include "window_mouse_filter.hpp"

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

corehost::console::mouse_input_event move(std::int32_t x, std::int32_t y)
{
    corehost::console::mouse_input_event input;
    input.action = corehost::console::mouse_action::move;
    input.x = x;
    input.y = y;
    return input;
}
} // namespace

int main()
{
    using corehost::console::mouse_action;
    using corehost::console::mouse_input_event;
    using corehost::console::mouse_tracking_mode;
    using corehost::window::window_mouse_filter;

    window_mouse_filter filter;
    const auto first = move(3, 7);
    check(!filter.suppresses(first, mouse_tracking_mode::button_event, 1), "first move is not suppressed");
    filter.note(first, mouse_tracking_mode::button_event, 1);
    check(filter.suppresses(first, mouse_tracking_mode::button_event, 1),
          "repeated move in the same cell is suppressed");
    check(!filter.suppresses(move(4, 7), mouse_tracking_mode::button_event, 1),
          "move to another cell is not suppressed");
    check(!filter.suppresses(first, mouse_tracking_mode::any, 2), "tracking generation change clears the filter state");

    auto press = first;
    press.action = mouse_action::press;
    check(!filter.suppresses(press, mouse_tracking_mode::any, 2), "button actions are never suppressed");
    check(!filter.suppresses(first, mouse_tracking_mode::button, 2),
          "button tracking does not use same-cell suppression");
    check(!filter.suppresses(first, mouse_tracking_mode::none, 2),
          "disabled tracking does not use same-cell suppression");

    filter.note(first, mouse_tracking_mode::any, 2);
    check(filter.suppresses(first, mouse_tracking_mode::any, 2), "any tracking suppresses repeated same-cell moves");
    filter.note(first, mouse_tracking_mode::button, 2);

    if (failures != 0)
    {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("window mouse filter test passed\n");
    return 0;
}

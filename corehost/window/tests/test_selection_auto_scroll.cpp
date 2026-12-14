#include "selection_auto_scroll.hpp"

#include <cstdio>
#include <cstdlib>

namespace
{
using corehost::window::selection_auto_scroll_direction;

int failures = 0;

void check(bool condition, const char *what)
{
    if (!condition)
    {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", what);
    }
}

selection_auto_scroll_direction at(int y, int height, float cell_height, std::uint32_t edge_rows)
{
    return corehost::window::selection_auto_scroll_at(static_cast<corehost::interop::window_offset>(y),
                                                      static_cast<corehost::interop::window_dimension>(height),
                                                      cell_height, edge_rows);
}
} // namespace

int main()
{
    check(at(0, 100, 20.0f, 1) == selection_auto_scroll_direction::up, "top row scrolls up");
    check(at(99, 100, 20.0f, 1) == selection_auto_scroll_direction::down, "bottom row scrolls down");
    check(at(50, 100, 20.0f, 1) == selection_auto_scroll_direction::none, "middle does not scroll");
    check(at(-1, 100, 20.0f, 1) == selection_auto_scroll_direction::up, "above client scrolls up");
    check(at(100, 100, 20.0f, 1) == selection_auto_scroll_direction::down, "below client scrolls down");

    check(at(39, 100, 20.0f, 2) == selection_auto_scroll_direction::up, "second edge row scrolls up");
    check(at(40, 100, 20.0f, 2) == selection_auto_scroll_direction::none, "below top edge does not scroll");
    check(at(59, 100, 20.0f, 2) == selection_auto_scroll_direction::none, "above bottom edge does not scroll");
    check(at(60, 100, 20.0f, 2) == selection_auto_scroll_direction::down, "second edge row from bottom scrolls down");

    check(at(0, 100, 20.0f, 0) == selection_auto_scroll_direction::none, "zero edge rows disables scrolling");
    check(at(0, 100, 0.0f, 1) == selection_auto_scroll_direction::none, "zero cell height disables scrolling");
    check(at(0, 0, 20.0f, 1) == selection_auto_scroll_direction::none, "zero client height disables scrolling");

    check(at(49, 100, 20.0f, 1000) == selection_auto_scroll_direction::up, "oversized edge rows use top half");
    check(at(50, 100, 20.0f, 1000) == selection_auto_scroll_direction::down, "oversized edge rows use bottom half");

    if (failures != 0)
    {
        std::fprintf(stderr, "%d failures\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("selection auto scroll test passed\n");
    return EXIT_SUCCESS;
}

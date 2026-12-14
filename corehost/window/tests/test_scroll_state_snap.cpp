// Regression: a residual scroll offset below the row-cache threshold must be
// snapped consistently for painting and selection invalidation. Otherwise
// view_top() reports a fractional position while the row cache is built from
// the integer row, and clearing a selection can invalidate the wrong screen row.
#include "renderer_scroll_state.hpp"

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
    using namespace corehost::window;
    using corehost::interop::cell_extent;
    using corehost::interop::window_extent;

    renderer_view view{cell_extent{1, 102}};
    view.buffer().set_history_limit(300);
    view.buffer().scroll_up(102);
    view.buffer().scroll_up(9);
    check(view.history_size() == 111, "test setup must have 111 history rows");

    renderer_scroll_state state;
    state.set_client_size(window_extent{1141, 2050});
    renderer_row_cache rows;
    rows.reset(1, 102);

    check(state.update(view, rows, 102, 1.0f, 20.0f, false), "first update must build rows");

    // The reported drag value: 47 pixels of thumb travel gives 100.00999000999.
    view.set_scroll_pixels(100.00999000999);
    check(state.update(view, rows, 102, 1.0f, 20.0f, false), "near-zero scroll must update");
    check(state.fraction() == 0.0f, "near-zero residual must report zero fraction");
    check(state.pixels() == 100.0, "published pixels must be snapped to the integer row");
    check(view.scroll_pixels() == 100.0, "renderer view must agree with published pixels");
    check(state.view_top(20.0f) == 106.0, "view top must match the row cache mapping");

    // An exact integer offset has the same mapping and must remain unchanged.
    view.set_scroll_pixels(100.0);
    state.update(view, rows, 102, 1.0f, 20.0f, false);
    check(state.fraction() == 0.0f, "exact offset must report zero fraction");
    check(state.pixels() == 100.0, "exact offset must stay unchanged");
    check(state.view_top(20.0f) == 106.0, "exact offset must keep the same view top");

    if (failures != 0)
    {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}

#include "window_geometry_calculations.hpp"

#include <cmath>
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

bool approx(double lhs, double rhs) noexcept
{
    return std::abs(lhs - rhs) <= 0.0001;
}
} // namespace

int main()
{
    using namespace corehost::interop;

    check(scroll_window_minimum_rows(30) == 32, "K minimum respects the two-row guard");
    check(scroll_window_rows(30, 10) == 32, "K capacity never drops below the guard");
    check(scroll_window_rows(30, 91) == 91, "K capacity honors the retained budget");
    check(scroll_window_max_rows(30, 800.0, 20.0) == 349, "K budget uses the shared layout formula");

    const auto bottom_window = scroll_window(30, 91, 0, 200);
    check(bottom_window.top == 109 && bottom_window.rows == 91, "bottom K window clamps to the row range");
    const auto locked_window = scroll_window(30, 91, 101, 200);
    check(locked_window.top == 70 && locked_window.rows == 91, "K window centers on F");
    const auto top_window = scroll_window(30, 91, 1, 200);
    check(top_window.top == 0 && top_window.rows == 91, "top K window clamps to history top");

    check(approx(cell_line_height(10.0f, 5.0f, 1.0f), 16.0), "line height sums ascent, descent and line gap");
    check(approx(content_width_for_client(1000.0f, 16.0f), 984.0), "content width subtracts the scrollbar");
    check(approx(content_width_for_client(4.0f, 16.0f), 1.0), "content width keeps the one-pixel floor");
    check(grid_columns(984.0f, 7.5f) == 131, "grid columns use the content width and cell advance");
    check(grid_rows(800.0f, 18.6f) == 43, "grid rows use the content height and line height");
    check(grid_columns(1.0f, 10.0f) == 1 && grid_rows(1.0f, 10.0f) == 1, "grid extents keep one row and column");
    check(approx(client_width_for_columns(131, 7.5f, 16.0f), 998.5), "column count maps back to client width");
    check(approx(client_height_for_rows(43, 18.6f), 799.8), "row count maps back to client height");
    const auto client_extent = client_extent_for_grid(131, 43, 7.5f, 18.6f, 16.0f);
    check(approx(client_extent.width, 998.5) && approx(client_extent.height, 799.8),
          "grid inverse produces the client extent");

    check(scroll_anchor_top(0, 111) == 111, "F=0 anchors to M");
    check(scroll_anchor_top(107, 111) == 106, "F>0 anchors to row F-1");
    check(scroll_total_rows(111, 2) == 113, "virtual row total includes history and visible rows");
    check(approx(scroll_pixels(0, 111, 5.0, 20.0), 5.0), "F=0 pixel position includes residual");
    check(approx(scroll_pixels(107, 111, 0.0, 20.0), 100.0), "F>0 row position is measured above M");
    check(approx(scroll_pixels(107, 111, 7.0, 20.0), 93.0), "F>0 pixel position subtracts residual");
    check(approx(scroll_view_top(10, 5.0, 20.0), 9.75), "view top converts pixels into fractional rows");
    check(approx(scroll_view_top(111, 100.0, 20.0), 106.0), "view top follows F and residual");
    check(approx(scroll_row_from_bottom(115.0, 20.0), 5.75), "UIA row position is measured from the bottom");

    const auto bottom_visible = scroll_visible_window(0, 111, 2);
    check(bottom_visible.top == 111 && bottom_visible.rows == 2, "F=0 visible window covers M");
    const auto aligned_visible = scroll_visible_window(107, 111, 2);
    check(aligned_visible.top == 106 && aligned_visible.rows == 2, "F>0 visible window covers N integer rows");
    const auto top_visible = scroll_visible_window(1, 111, 2);
    check(top_visible.top == 0 && top_visible.rows == 2, "F=1 visible window starts at history top");

    const auto exact_bottom = scroll_display_window(0, 111, 0.0, 2);
    check(exact_bottom.top == 111 && exact_bottom.rows == 2, "zero residual keeps the exact M display window");
    const auto partial_top = scroll_display_window(0, 111, 5.0, 2);
    check(partial_top.top == 110 && partial_top.rows == 3, "F=0 residual includes the history row above M");
    const auto partial_bottom = scroll_display_window(107, 111, 5.0, 2);
    check(partial_bottom.top == 106 && partial_bottom.rows == 3, "F>0 residual includes the extra bottom row");

    if (failures != 0)
    {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("window geometry calculations test passed\n");
    return 0;
}

#include "window_app_calculations.hpp"

#include <cstdio>

int main()
{
    const auto rect = corehost::window::window_app_calculations::caret_cell_rect(
        corehost::interop::window_extent{1000, 800}, corehost::interop::cell_position{3, 4},
        corehost::interop::to_column_count(100), corehost::interop::to_row_count(50));
    if (rect.left != 30 || rect.top != 64 || rect.right != 40 || rect.bottom != 80)
    {
        std::fprintf(stderr, "caret cell rect mismatch: %ld,%ld,%ld,%ld\n", rect.left, rect.top, rect.right,
                     rect.bottom);
        return 1;
    }
    std::printf("window app calculations test passed\n");
    return 0;
}

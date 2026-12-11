// 增量滚动的纯计算：屏幕行→虚拟行映射 = history - (whole + extra) + y。
// fraction 非零时 extra=1，所以跨过 fraction==0 时映射会整体错一行；
// 重排量、像素平移与需要重画的行都必须计入这一项。
// （真实 bug：拖拽到顶部时同一行内容被画两遍。）

#include "renderer_scroll_repaint.hpp"

#include <cstdio>
#include <cstdlib>
#include <vector>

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

std::vector<corehost::interop::row_count> repaint(int shift, float pixel_shift, std::size_t rows)
{
    std::vector<corehost::interop::row_count> out(rows);
    const auto count = corehost::window::scroll_repaint_rows(shift, pixel_shift, rows, out);
    out.resize(count);
    return out;
}

bool contains(const std::vector<corehost::interop::row_count> &rows, std::size_t y)
{
    for (const auto row : rows)
    {
        if (static_cast<std::size_t>(row) == y)
        {
            return true;
        }
    }
    return false;
}
} // namespace

int main()
{
    using corehost::window::scroll_pixel_shift;
    using corehost::window::scroll_repaint_rows;
    using corehost::window::scroll_row_shift;

    // 1) 整行滚动（两帧都没有小数偏移）：重排 delta 行，顶部新行重画。
    {
        check(scroll_row_shift(3, 0.0f, 0.0f) == 3, "whole-row shift must equal delta");
        check(scroll_pixel_shift(3, 0.0f, 0.0f) == 3.0f, "whole-row pixels must equal delta");
        const auto rows = repaint(3, 3.0f, 10);
        check(contains(rows, 0) && contains(rows, 1) && contains(rows, 2), "top rows must be repainted");
        check(rows.size() <= 10, "dirty rows must not exceed the viewport");
    }

    // 2) fraction 0 → 非 0：多出 extra 行，映射整体下移一行。
    {
        check(scroll_row_shift(0, 0.5f, 0.0f) == 1, "entering the fractional row must shift content by one row");
        check(scroll_pixel_shift(0, 0.5f, 0.0f) == 0.5f, "pixel shift must use fraction pixels");
        const auto rows = repaint(1, 0.5f, 10);
        check(contains(rows, 0), "the new top row must be repainted");
    }

    // 3) fraction 非 0 → 0：extra 行消失，映射整体上移一行。
    {
        check(scroll_row_shift(0, 0.0f, 0.5f) == -1, "leaving the fractional row must shift content up by one row");
        check(scroll_pixel_shift(0, 0.0f, 0.5f) == -0.5f, "pixel shift must drop the fraction");
        const auto rows = repaint(-1, -0.5f, 10);
        check(contains(rows, 9), "the new bottom row must be repainted");
    }

    // 4) 只有小数偏移变化（extra 不变）：内容行不变，只需补露出的边行。
    //    fraction 越大表示像素余量越小：fraction 减小 → 内容下移。
    {
        check(scroll_row_shift(0, 0.25f, 0.5f) == 0, "fraction-only change keeps row mapping");
        check(scroll_pixel_shift(0, 0.25f, 0.5f) == 0.25f, "fraction decrease moves content down");
        const auto down = repaint(0, 0.25f, 10);
        check(down.size() == 1 && contains(down, 0), "only the top row is exposed when content moves down");

        const auto up = repaint(0, -0.25f, 10);
        check(up.size() == 1 && contains(up, 9), "only the bottom row is exposed when content moves up");
    }

    // 5) 整行向上滚动：底部新行重画。
    {
        const auto rows = repaint(-2, -2.0f, 10);
        check(contains(rows, 8) && contains(rows, 9), "bottom rows must be repainted");
    }

    // 6) 几何完全不变：不需要重画。
    {
        const auto rows = repaint(0, 0.0f, 10);
        check(rows.empty(), "no geometry change must not dirty rows");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "scroll repaint test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("scroll repaint test passed\n");
    return EXIT_SUCCESS;
}

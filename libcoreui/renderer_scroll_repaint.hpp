#pragma once

#include "libinterop/cell_geometry.hpp"

#include <cstddef>
#include <span>

namespace corehost::window
{

// 增量滚动的纯计算部分。屏幕行与虚拟行的映射由三部分组成：
//   virtual_row(y) = history - (whole + extra) + y
// 其中 whole 是整行滚动量，extra 是"小数偏移非零时多覆盖一行"。
// 因此相邻两帧之间内容重排的行数必须同时包含 Δwhole 与 Δextra；只按
// Δwhole 重排会在 fraction 跨过 0 时错一行（拖拽到顶部时表现为同一行
// 内容重复）。像素平移同理，要把小数部分换算成 pixels = whole + frac_px。

// 内容重排的行数（屏幕行索引的增量）。
[[nodiscard]] inline int scroll_row_shift(int delta, float fraction, float last_fraction) noexcept
{
    const auto extra = [](float value) noexcept { return value != 0.0f ? 1 : 0; };
    return delta + extra(fraction) - extra(last_fraction);
}

// 内容的像素平移（单位：行高）。pixels = whole + frac_px，
// frac_px = fraction != 0 ? 1 - fraction : 0。
[[nodiscard]] inline float scroll_pixel_shift(int delta, float fraction, float last_fraction) noexcept
{
    const auto frac_px = [](float value) noexcept { return value != 0.0f ? 1.0f - value : 0.0f; };
    return static_cast<float>(delta) + frac_px(fraction) - frac_px(last_fraction);
}

// 增量滚动后需要重画的行（写入 out，返回行数）：
//   - shift > 0：顶部 shift 行是刚进入缓存的新内容；
//   - shift < 0：底部 -shift 行是新内容；
//   - pixel_shift > 0：内容下移，顶边露出新像素条，补第 0 行；
//   - pixel_shift < 0：内容上移，底边露出新像素条，补最后一行。
// 调用方需保证 |shift| < rows。
inline std::size_t scroll_repaint_rows(int shift, float pixel_shift, std::size_t rows,
                                       std::span<interop::row_count> out) noexcept
{
    if (rows == 0 || out.size() < rows)
    {
        return 0;
    }

    std::size_t count = 0;
    const auto mark = [&](std::size_t y) {
        if (y < rows && count < out.size())
        {
            out[count++] = interop::to_row_count(y);
        }
    };

    if (shift > 0)
    {
        for (int y = 0; y < shift; ++y)
        {
            mark(static_cast<std::size_t>(y));
        }
    }
    else if (shift < 0)
    {
        const auto amount = static_cast<std::size_t>(-shift);
        for (std::size_t y = rows - amount; y < rows; ++y)
        {
            mark(y);
        }
    }

    if (pixel_shift > 0.0f)
    {
        mark(0);
    }
    else if (pixel_shift < 0.0f)
    {
        mark(rows - 1);
    }

    return count;
}

} // namespace corehost::window

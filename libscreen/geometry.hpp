#pragma once

#include "libinterop/cell_geometry.hpp"
#include "libinterop/win32_types.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>

namespace corehost::screen
{

struct coord
{
    std::int32_t x{};
    std::int32_t y{};

    friend constexpr bool operator==(const coord &, const coord &) noexcept = default;
};

[[nodiscard]] inline coord from_win32(interop::win32::coord value) noexcept
{
    return coord{value.x, value.y};
}

[[nodiscard]] inline interop::win32::coord to_win32(coord value) noexcept
{
    return interop::win32::coord{static_cast<std::int16_t>(value.x), static_cast<std::int16_t>(value.y)};
}

[[nodiscard]] inline interop::cell_rect from_win32(interop::win32::small_rect value) noexcept
{
    return interop::from_console_rect(value);
}

[[nodiscard]] inline interop::win32::small_rect to_win32(interop::cell_rect value) noexcept
{
    return interop::to_console_rect(value);
}
class viewport
{
  public:
    viewport() noexcept
    {
        reset_to_buffer(interop::cell_extent{1, 1});
    }

    explicit viewport(interop::cell_extent buffer_size) noexcept
    {
        reset_to_buffer(buffer_size);
    }

    [[nodiscard]] interop::cell_rect bounds() const noexcept
    {
        return bounds_;
    }

    [[nodiscard]] coord origin() const noexcept
    {
        return coord{bounds_.x, bounds_.y};
    }

    [[nodiscard]] interop::cell_extent size() const noexcept
    {
        return {bounds_.width, bounds_.height};
    }

    [[nodiscard]] bool contains(coord value) const noexcept
    {
        return value.x >= bounds_.x && value.x < static_cast<std::int32_t>(bounds_.x) + bounds_.width &&
               value.y >= bounds_.y && value.y < static_cast<std::int32_t>(bounds_.y) + bounds_.height;
    }

    [[nodiscard]] coord relative(coord buffer_position) const noexcept
    {
        return coord{buffer_position.x - bounds_.x, buffer_position.y - bounds_.y};
    }

    [[nodiscard]] coord absolute(coord relative_position) const noexcept
    {
        return coord{bounds_.x + relative_position.x, bounds_.y + relative_position.y};
    }

    [[nodiscard]] bool set_rect(interop::cell_rect requested, interop::cell_extent buffer_size) noexcept
    {
        const auto old = bounds_;
        const auto buffer_width = dimension(buffer_size.columns);
        const auto buffer_height = dimension(buffer_size.rows);
        const auto width = std::clamp<std::int32_t>(requested.width, 1, buffer_width);
        const auto height = std::clamp<std::int32_t>(requested.height, 1, buffer_height);
        const auto left = std::clamp<std::int32_t>(requested.x, 0, buffer_width - width);
        const auto top = std::clamp<std::int32_t>(requested.y, 0, buffer_height - height);
        bounds_ =
            interop::cell_rect{static_cast<interop::column_count>(left), static_cast<interop::row_count>(top),
                               static_cast<interop::column_count>(width), static_cast<interop::row_count>(height)};
        return old != bounds_;
    }

    [[nodiscard]] bool set_origin(coord requested, interop::cell_extent buffer_size) noexcept
    {
        const auto current = size();
        const auto x = std::clamp<std::int32_t>(requested.x, 0, std::numeric_limits<interop::column_count>::max());
        const auto y = std::clamp<std::int32_t>(requested.y, 0, std::numeric_limits<interop::row_count>::max());
        return set_rect(interop::make_cell_rect(static_cast<std::size_t>(x), static_cast<std::size_t>(y),
                                                current.columns, current.rows),
                        buffer_size);
    }

    [[nodiscard]] bool set_size(interop::cell_extent requested, interop::cell_extent buffer_size) noexcept
    {
        return set_rect(interop::cell_rect{bounds_.x, bounds_.y, requested.columns, requested.rows}, buffer_size);
    }

    [[nodiscard]] bool clamp_to_buffer(interop::cell_extent buffer_size) noexcept
    {
        return set_rect(bounds_, buffer_size);
    }

    [[nodiscard]] bool snap_to_cursor(coord cursor, interop::cell_extent buffer_size) noexcept
    {
        auto next = origin();
        const auto right = static_cast<std::int32_t>(bounds_.x) + bounds_.width - 1;
        const auto bottom = static_cast<std::int32_t>(bounds_.y) + bounds_.height - 1;
        if (cursor.x < bounds_.x)
        {
            next.x = cursor.x;
        }
        else if (cursor.x > right)
        {
            next.x += cursor.x - right;
        }

        if (cursor.y < bounds_.y)
        {
            next.y = cursor.y;
        }
        else if (cursor.y > bottom)
        {
            next.y += cursor.y - bottom;
        }

        return set_origin(next, buffer_size);
    }

    void reset_to_buffer(interop::cell_extent buffer_size) noexcept
    {
        const auto width = dimension(buffer_size.columns);
        const auto height = dimension(buffer_size.rows);
        bounds_ = interop::cell_rect{0, 0, static_cast<interop::column_count>(width),
                                     static_cast<interop::row_count>(height)};
    }

  private:
    static constexpr std::int32_t dimension(std::uint16_t value) noexcept
    {
        return std::max<std::int32_t>(value, 1);
    }

    interop::cell_rect bounds_{};
};

} // namespace corehost::screen

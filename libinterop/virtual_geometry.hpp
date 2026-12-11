#pragma once

#include "cell_geometry.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace corehost::interop
{
// History and virtual row indexes may exceed the visible uint16 grid.
using history_row_count = std::uint32_t;
using virtual_row_count = std::uint32_t;
using virtual_row_index = std::uint32_t;

struct virtual_extent
{
    column_count columns{};
    virtual_row_count rows{};
};

static_assert(sizeof(virtual_extent) == 8);

[[nodiscard]] constexpr history_row_count to_history_row_count(std::size_t value) noexcept
{
    assert(value <= std::numeric_limits<history_row_count>::max());
    return static_cast<history_row_count>(value);
}

[[nodiscard]] constexpr virtual_row_count to_virtual_row_count(std::size_t value) noexcept
{
    assert(value <= std::numeric_limits<virtual_row_count>::max());
    return static_cast<virtual_row_count>(value);
}

[[nodiscard]] constexpr virtual_row_index to_virtual_row_index(std::size_t value) noexcept
{
    assert(value <= std::numeric_limits<virtual_row_index>::max());
    return static_cast<virtual_row_index>(value);
}
} // namespace corehost::interop

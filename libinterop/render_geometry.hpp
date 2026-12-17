#pragma once

#include <cstdint>

namespace corehost::interop
{
// Render-space geometry uses float per quad; virtual content height and scroll
// offsets use double because scrollback can span a very large pixel range.
using render = float;
using dip = float;
using virtual_render_height = double;
using scroll_render = double;
// Fractional row delta used by wheel/animation scrolling before it is
// converted to a pixel offset with the current row height.
using scroll_rows = double;

// Renderer-side quantities that are not cell-grid/virtual-row coordinates.
using element_count = std::uint32_t; // quad/image collections
using array_index = std::uint16_t;   // fixed 32x32 masks and small vertex arrays
using animation_frame_count = std::uint8_t;
using wait_handle_count = std::uint8_t;

struct render_extent
{
    render width{};
    render height{};
};

struct dip_extent
{
    dip width{};
    dip height{};
};

static_assert(sizeof(render_extent) == 8);
static_assert(sizeof(dip_extent) == 8);
} // namespace corehost::interop

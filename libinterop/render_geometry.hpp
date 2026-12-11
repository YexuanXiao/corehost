#pragma once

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

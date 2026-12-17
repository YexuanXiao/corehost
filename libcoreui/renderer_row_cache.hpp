#pragma once

#include "renderer_view.hpp"
#include "libscreen/screen_buffer.hpp"

#include <cassert>
#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace corehost::window
{
// Owns the renderer's retained screen rows. Each slot keeps the screen buffer's
// own row_block (cells, row state and row-local grapheme store), so the renderer
// never flattens or re-owns grapheme storage.
class renderer_row_cache
{
  public:
    renderer_row_cache() = default;
    renderer_row_cache(const renderer_row_cache &) = delete;
    renderer_row_cache &operator=(const renderer_row_cache &) = delete;

    void reset(interop::column_count columns, interop::row_count rows)
    {
        rows_.resize(rows);
        for (auto &row : rows_)
        {
            row.cells.assign(columns, screen::cell{});
            row.state = {};
            row.graphemes.clear();
        }
        styles_ = {};
    }

    void update_on_frame(const renderer_view &view, interop::virtual_row_index window_top, interop::row_count rows,
                         interop::row_count slot_begin, interop::row_count slot_end, interop::row_count slot_shift = 0)
    {
        copy_ring_row_range(view, window_top, rows, slot_begin, slot_end, slot_shift);
    }

    [[nodiscard]] const screen::cell &cell_at(interop::column_count x, interop::row_count y) const noexcept
    {
        assert(y < rows_.size());
        assert(x < rows_[y].cells.size());
        return rows_[y].cells[x];
    }

    [[nodiscard]] const screen::text_style &style_of(const screen::cell &value) const noexcept
    {
        return styles_.at(value.style());
    }

    [[nodiscard]] std::span<const char16_t> cluster_of(const screen::cell &value, interop::row_count y) const noexcept
    {
        assert(y < rows_.size());
        if (!value.has_cluster())
        {
            return {};
        }
        return rows_[y].graphemes.view(screen::grapheme_store::ref{value.offset(), value.length()});
    }

    [[nodiscard]] std::u16string_view text_of(interop::column_count x, interop::row_count y) const noexcept
    {
        assert(y < rows_.size());
        assert(x < rows_[y].cells.size());
        return rows_[y].text_of(x);
    }

    [[nodiscard]] const screen::style_table &styles() const noexcept
    {
        return styles_;
    }

  private:
    void copy_ring_row(const renderer_view &view, interop::virtual_row_index window_top, interop::row_count row_count,
                       interop::row_count slot, screen::row_block &row, interop::row_count slot_shift)
    {
        assert(row_count != 0 && slot < row_count);
        const auto &screen = view.buffer();
        const auto start_slot = (window_top % row_count + slot_shift % row_count) % row_count;
        const auto virtual_y = window_top + ((slot + row_count - start_slot) % row_count);
        const auto history = static_cast<interop::history_row_count>(screen.history_size());
        if (virtual_y < history)
        {
            row = screen.copy_history_row(virtual_y);
            return;
        }
        const auto screen_y = virtual_y - history;
        if (screen_y < screen.height())
        {
            row = screen.block(screen_y);
            return;
        }
        row.cells.assign(screen.width(), screen::cell{});
        row.state = {};
        row.graphemes.clear();
    }

    void copy_ring_row_range(const renderer_view &view, interop::virtual_row_index window_top,
                             interop::row_count row_count, interop::row_count slot_begin, interop::row_count slot_end,
                             interop::row_count slot_shift)
    {
        assert(slot_begin <= slot_end && slot_end <= row_count);
        const auto &screen = view.buffer();
        styles_ = screen.styles();
        if (rows_.size() != row_count)
        {
            rows_.resize(row_count);
        }
        for (interop::row_count slot = slot_begin; slot < slot_end; ++slot)
        {
            copy_ring_row(view, window_top, row_count, slot, rows_[slot], slot_shift);
        }
    }

    std::vector<screen::row_block> rows_;
    screen::style_table styles_;
};
} // namespace corehost::window

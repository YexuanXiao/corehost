#pragma once

#include "renderer_row_applier.hpp"
#include "renderer_view.hpp"
#include "libscreen/screen_buffer.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <vector>

namespace corehost::window
{
// Owns the worker's persistent cell grid and the row snapshots used by the
// renderer. Keeping copy/apply operations here prevents the worker from
// knowing about row blocks, grapheme remapping or dirty-row bookkeeping.
class renderer_row_cache
{
  public:
    renderer_row_cache() = default;
    renderer_row_cache(const renderer_row_cache &) = delete;
    renderer_row_cache &operator=(const renderer_row_cache &) = delete;

    void reset(std::size_t columns, std::size_t rows)
    {
        columns_ = columns;
        cell_state_.assign(columns * (rows + 1), screen::cell{});
        updates_.clear();
        scroll_rows_.clear();
        styles_ = {};
        graphemes_.clear();
        dirty_rows_.clear();
        dirty_full_ = true;
    }

    void prepare_scrolled_rows(renderer_view &view, std::size_t whole, std::size_t extra_rows)
    {
        view.copy_scrolled_rows(whole, scroll_rows_, styles_, extra_rows);
    }

    void apply_prepared_scrolled_rows(std::size_t columns, std::size_t rows)
    {
        detail::apply_scrolled_rows(cell_state_, columns, rows, scroll_rows_, graphemes_);
    }

    bool prepare_updates(renderer_view &view)
    {
        (void)view.copy_updates(updates_, styles_, view.dirty_full);
        dirty_full_ = view.dirty_full;
        dirty_rows_.assign(view.dirty_rows.begin(), view.dirty_rows.end());
        return dirty_full_ || !dirty_rows_.empty();
    }
    void apply_prepared_updates(std::size_t columns, std::size_t rows)
    {
        detail::apply_row_updates(cell_state_, columns, rows, updates_, dirty_rows_, dirty_full_, graphemes_);
    }

    [[nodiscard]] std::size_t row_nonspace(std::size_t columns, std::size_t y) const noexcept
    {
        std::size_t count = 0;
        for (std::size_t x = 0; x < columns; ++x)
        {
            const auto &value = cell_at(x, y, columns);
            if (value.primary() != 0 && value.primary() != u' ')
            {
                ++count;
            }
        }
        return count;
    }

    [[nodiscard]] const screen::cell &cell_at(std::size_t x, std::size_t y, std::size_t columns) const noexcept
    {
        return cell_state_[y * columns + x];
    }

    [[nodiscard]] const screen::text_style &style_of(const screen::cell &value) const noexcept
    {
        return styles_.at(value.style());
    }

    [[nodiscard]] std::span<const char16_t> cluster_of(const screen::cell &value) const noexcept
    {
        if (!value.has_cluster())
        {
            return {};
        }
        return graphemes_.view(screen::grapheme_store::ref{value.offset(), value.length()});
    }

    [[nodiscard]] std::span<const screen::cell> cells() const noexcept
    {
        return cell_state_;
    }

    [[nodiscard]] const screen::style_table &styles() const noexcept
    {
        return styles_;
    }

    [[nodiscard]] bool dirty_full() const noexcept
    {
        return dirty_full_;
    }

    [[nodiscard]] std::span<const interop::row_count> dirty_rows() const noexcept
    {
        return dirty_rows_;
    }

    void mark_rows_dirty(std::span<const interop::row_count> rows)
    {
        for (const auto y : rows)
        {
            if (std::find(dirty_rows_.begin(), dirty_rows_.end(), y) == dirty_rows_.end())
            {
                dirty_rows_.push_back(y);
            }
        }
    }

    void clear_dirty_rows() noexcept
    {
        dirty_rows_.clear();
        dirty_full_ = false;
    }

    [[nodiscard]] std::size_t scroll_row_count() const noexcept
    {
        return scroll_rows_.size();
    }

    [[nodiscard]] const screen::row_block &update_row(std::size_t y) const noexcept
    {
        return updates_[y];
    }

  private:
    std::size_t columns_{};
    std::vector<screen::cell> cell_state_;
    std::vector<screen::row_block> updates_;
    std::vector<screen::row_block> scroll_rows_;
    screen::style_table styles_;
    screen::grapheme_store graphemes_;
    std::vector<interop::row_count> dirty_rows_;
    bool dirty_full_{true};
};
} // namespace corehost::window

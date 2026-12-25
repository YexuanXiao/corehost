#pragma once

#include "libconsolestate/console_state.hpp"
#include "libconsole/console_context.hpp"

#include "libscreen/image.hpp"
#include "libscreen/screen_buffer.hpp"
#include "libinterop/window_geometry_calculations.hpp"
#include "libinterop/window_geometry.hpp"
#include "libinterop/render_geometry.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace corehost::window
{

// 一次拉取所需的全部输入。指针只在 sync_from() 期间有效；调用方必须持有
// 控制台锁，并负责在此之前把它自己的变化标志（滚动/切屏/viewport/清历史）
// 折算成这里的布尔值。
struct renderer_sync_input
{
    screen::screen_buffer &screen;
    corehost::console::console_state &state;
    bool force_full{};
    bool virtual_full{};
    interop::row_count scrolled_rows{};
    bool scrollback_cleared{};
    bool focused{};
    interop::window_extent client_size{};
    UINT dpi{};
    interop::row_window history_window{};
    const corehost::console::selection_range *selection_override{};

    renderer_sync_input(screen::screen_buffer &screen_value, corehost::console::console_state &state_value) noexcept
        : screen{screen_value}, state{state_value}
    {
    }
};

// Complete renderer snapshot. It owns a screen/state copy so render_worker can
// be instantiated without console&; scroll/resize are model state, not calls
// back into the console.
class renderer_view
{
  public:
    renderer_view(interop::cell_extent size) : screen_{size}
    {
    }

    renderer_view(const renderer_view &) = delete;
    renderer_view &operator=(const renderer_view &) = delete;
    renderer_view(renderer_view &&) noexcept = default;
    renderer_view &operator=(renderer_view &&) noexcept = default;

    [[nodiscard]] screen::screen_buffer &buffer() noexcept
    {
        return screen_;
    }

    [[nodiscard]] const screen::screen_buffer &buffer() const noexcept
    {
        return screen_;
    }

    [[nodiscard]] interop::column_count width() const noexcept
    {
        return screen_.width();
    }

    [[nodiscard]] interop::row_count height() const noexcept
    {
        return screen_.height();
    }

    [[nodiscard]] bool alternate_active() const noexcept
    {
        return alternate_active_;
    }

    [[nodiscard]] bool screen_reversed() const noexcept
    {
        return screen_reversed_;
    }

    [[nodiscard]] UINT dpi() const noexcept
    {
        return dpi_;
    }

    void set_alternate_active(bool active) noexcept
    {
        alternate_active_ = active;
    }

    [[nodiscard]] const corehost::console::selection_range &selection() const noexcept
    {
        return selection_copy_;
    }

    [[nodiscard]] screen::coord cursor_position() const noexcept
    {
        return screen_.cursor_position();
    }

    [[nodiscard]] const corehost::console::cursor_state &cursor_appearance() const noexcept
    {
        return cursor_appearance_;
    }

    [[nodiscard]] const corehost::console::terminal_colors &terminal_colors() const noexcept
    {
        return colors_;
    }

    [[nodiscard]] const screen::image_pixels *image_pixels(std::uint32_t image_id) const noexcept
    {
        return screen_.images().pixels(image_id);
    }

    [[nodiscard]] std::uint64_t image_generation(std::uint32_t image_id) const noexcept
    {
        return screen_.images().generation(image_id);
    }
    [[nodiscard]] bool selection_contains(interop::column_count x, interop::virtual_row_index y) const noexcept
    {
        return selection_copy_.active && selection_copy_.contains(x, y);
    }

    [[nodiscard]] const screen::image_fragment *image_of(const screen::cell &value) const noexcept
    {
        const auto id = value.image_fragment_id();
        return id < screen_.images().size() ? &screen_.images().at(id) : nullptr;
    }

    [[nodiscard]] interop::window_extent client_size() const noexcept
    {
        return client_size_;
    }
    [[nodiscard]] interop::history_row_count history_size() const noexcept
    {
        return history_size_;
    }

    // Copies one full-history virtual row. Returns false when the row is outside
    // the mirrored history slice or beyond history + active page; the row cache
    // then paints a blank row.
    [[nodiscard]] bool copy_virtual_row(interop::virtual_row_index virtual_row, screen::row_block &destination) const
    {
        if (virtual_row < history_size_)
        {
            if (virtual_row < history_base_ || virtual_row - history_base_ >= screen_.history_size())
            {
                return false;
            }
            destination = screen_.copy_history_row(virtual_row - history_base_);
            return true;
        }
        const auto screen_row = virtual_row - history_size_;
        if (screen_row < screen_.height())
        {
            destination = screen_.block(screen_row);
            return true;
        }
        return false;
    }

    [[nodiscard]] const screen::style_table &styles() const noexcept
    {
        return screen_.styles();
    }

    [[nodiscard]] interop::history_row_count history_trimmed_this_sync() const noexcept
    {
        return history_trimmed_this_sync_;
    }

    [[nodiscard]] bool history_rebuilt_this_sync() const noexcept
    {
        return history_rebuilt_this_sync_;
    }

    [[nodiscard]] bool history_changed_this_sync() const noexcept
    {
        return history_rebuilt_this_sync_ || history_trimmed_this_sync_ != 0;
    }

    [[nodiscard]] bool has_focus() const noexcept
    {
        return focused_;
    }

    [[nodiscard]] bool scrollbar_hovered() const noexcept
    {
        return scrollbar_hovered_;
    }

    void set_selection(interop::column_count anchor_x, interop::virtual_row_index anchor_y,
                       interop::column_count caret_x, interop::virtual_row_index caret_y)
    {
        selection_copy_ = {.active = true,
                           .mode = corehost::console::selection_mode::block,
                           .anchor_x = anchor_x,
                           .anchor_y = anchor_y,
                           .caret_x = caret_x,
                           .caret_y = caret_y};
    }

    void set_selection(const corehost::console::selection_range &value) noexcept
    {
        selection_copy_ = value;
    }

    void set_scrollbar_hovered(bool hovered) noexcept
    {
        scrollbar_hovered_ = hovered;
    }

    void clear_damage() noexcept
    {
        dirty_full_ = false;
        dirty_rows_.clear();
        dirty_virtual_rows_.clear();
        dirty_virtual_full_ = false;
        history_trimmed_this_sync_ = 0;
        history_rebuilt_this_sync_ = false;
    }

    void resize(interop::cell_extent size)
    {
        screen_.resize(size, screen::default_cell_style);
    }

    // 持控制台锁调用：把源状态增量同步进本镜像（历史只追加、可见行按脏区
    // 复制、图片按 id 追加），并刷新渲染器自己的脏区记录。返回 true 表示
    // 有内容变化，调用方需要重建 quad。
    bool sync_from(const renderer_sync_input &input);

    [[nodiscard]] bool dirty_full() const noexcept
    {
        return dirty_full_;
    }

    [[nodiscard]] std::span<const interop::row_count> dirty_rows() const noexcept
    {
        return dirty_rows_;
    }

    [[nodiscard]] bool dirty_virtual_full() const noexcept
    {
        return dirty_virtual_full_;
    }

    [[nodiscard]] std::span<const interop::virtual_row_index> dirty_virtual_rows() const noexcept
    {
        return dirty_virtual_rows_;
    }

  private:
    screen::screen_buffer screen_;
    corehost::console::cursor_state cursor_appearance_;
    corehost::console::terminal_colors colors_;
    corehost::console::selection_range selection_copy_;
    std::vector<interop::row_count> dirty_rows_;
    bool dirty_full_{true};
    // Virtual rows whose cells changed since the previous sync. Unlike
    // dirty_rows_ (screen rows), these survive output scroll: a screen row
    // moving into history keeps its virtual index.
    std::vector<interop::virtual_row_index> dirty_virtual_rows_;
    bool dirty_virtual_full_{};
    bool focused_{};
    interop::window_extent client_size_{};
    bool scrollbar_hovered_{};
    // The mirror always keeps its main page as the copy target. The source
    // alternate-page state is therefore tracked separately; using
    // screen_.alternate_active() here would require switching the mirror page
    // and auditing its history/scroll behavior.
    bool alternate_active_{};
    bool screen_reversed_{};
    UINT dpi_{};
    std::uint64_t history_appended_total_{};
    std::uint64_t history_trimmed_total_{};
    screen::history_reflow_generation_value history_reflow_generation_{};
    interop::history_row_count history_size_{};
    interop::virtual_row_index history_base_{};
    interop::history_row_count history_trimmed_this_sync_{};
    bool history_rebuilt_this_sync_{};
};

[[nodiscard]] inline bool renderer_view::sync_from(const renderer_sync_input &input)
{
    auto &source = input.screen;
    auto &source_state = input.state;

    bool full = input.force_full;
    history_trimmed_this_sync_ = 0;
    history_rebuilt_this_sync_ = false;
    dirty_virtual_rows_.clear();
    const bool dimensions_changed = width() != source.width() || height() != source.height();
    assert(input.dpi != 0);
    const bool dpi_changed = input.dpi != dpi_;
    if (dpi_changed)
    {
        dpi_ = input.dpi;
    }

    if (dimensions_changed)
    {
        // The mirror is a snapshot, not a second console. Reflowing its old
        // history+viewport here and then appending the source's post-resize
        // history can put the same row in both history and the viewport.
        // Recreate it at the source size and copy the authoritative rows below.
        const auto history_limit = screen_.history_limit();
        screen_ = screen::screen_buffer{interop::cell_extent{source.width(), source.height()}, history_limit};
        history_appended_total_ = 0;
        history_trimmed_total_ = 0;
        history_size_ = 0;
        history_base_ = 0;
        full = true;
    }

    const bool alternate_changed = alternate_active_ != source.alternate_active();
    if (alternate_changed)
    {
        full = true;
    }
    const bool screen_reversed = source_state.private_mode_enabled(console::private_mode::screen_reversed);
    const bool screen_reversed_changed = screen_reversed_ != screen_reversed;
    screen_reversed_ = screen_reversed;
    if (screen_reversed_changed)
    {
        full = true;
    }

    // History is only appended at the source. The source exposes monotonic
    // append/trim/reflow counters so the renderer can follow history without
    // reading or clearing damage flags, while only mirroring a bounded slice.
    const bool history_limit_changed = screen_.history_limit() != source.history_limit();
    const auto previous_history = history_size_;
    const auto history = static_cast<interop::history_row_count>(source.history_size());
    const auto source_appended = source.history_appended_total();
    const auto source_trimmed = source.history_trimmed_total();
    const auto source_reflow = source.history_reflow_generation();
    bool history_rebuilt = dimensions_changed || history_limit_changed || input.scrollback_cleared ||
                           source_appended < history_appended_total_ || source_trimmed < history_trimmed_total_ ||
                           source_reflow != history_reflow_generation_;
    std::uint64_t trim_delta{};
    if (!history_rebuilt)
    {
        trim_delta = source_trimmed - history_trimmed_total_;
    }

    const auto requested = input.history_window;
    const auto desired_base = static_cast<interop::history_row_count>(std::min<std::size_t>(requested.top, history));
    const auto desired_end = static_cast<interop::history_row_count>(
        std::min<std::size_t>(history, static_cast<std::size_t>(desired_base) + requested.rows));
    const auto desired_count = static_cast<interop::history_row_count>(desired_end - desired_base);
    const bool slice_changed = history_rebuilt || trim_delta != 0 || desired_base != history_base_ ||
                               desired_count != static_cast<interop::history_row_count>(screen_.history_size());

    std::vector<std::uint64_t> old_revisions;
    if (!history_rebuilt && slice_changed)
    {
        const auto old_count = static_cast<std::size_t>(screen_.history_size());
        old_revisions.reserve(old_count);
        for (std::size_t index = 0; index < old_count; ++index)
        {
            old_revisions.push_back(screen_.history_row_revision(index));
        }
    }

    if (history_rebuilt)
    {
        screen_.set_history_limit(source.history_limit());
        screen_.clear_history();
        for (auto index = desired_base; index < desired_end; ++index)
        {
            screen_.append_history(source.copy_history_row(index));
        }
        history_rebuilt_this_sync_ = true;
    }
    else if (slice_changed)
    {
        screen_.clear_history();
        for (auto index = desired_base; index < desired_end; ++index)
        {
            auto row = source.copy_history_row(index);
            const bool in_old_slice = index >= history_base_;
            const auto old_index = in_old_slice ? static_cast<std::size_t>(index - history_base_) : std::size_t{0};
            const bool changed = old_revisions.empty() || !in_old_slice || old_index >= old_revisions.size() ||
                                 old_revisions[old_index] != row.revision;
            if (changed)
            {
                dirty_virtual_rows_.push_back(index);
            }
            screen_.append_history(std::move(row));
        }
        if (trim_delta != 0)
        {
            history_trimmed_this_sync_ = static_cast<interop::history_row_count>(trim_delta);
        }
    }
    else if (trim_delta != 0)
    {
        history_trimmed_this_sync_ = static_cast<interop::history_row_count>(trim_delta);
    }

    history_size_ = history;
    history_base_ = desired_base;
    history_appended_total_ = source_appended;
    history_trimmed_total_ = source_trimmed;
    history_reflow_generation_ = source_reflow;
    const bool history_changed = history_rebuilt_this_sync_ || history_trimmed_this_sync_ != 0;

    dirty_virtual_full_ = dimensions_changed || history_rebuilt_this_sync_ || input.virtual_full || alternate_changed ||
                          screen_reversed_changed || (input.force_full && input.scrolled_rows == 0);
    if (!dirty_virtual_full_)
    {
        // Output scrolling moves screen rows into history without changing
        // their virtual indices. Mark newly appended history rows and visible
        // rows whose revision changed; the renderer never consumes source
        // damage flags.
        for (auto index = previous_history; index < history; ++index)
        {
            dirty_virtual_rows_.push_back(index);
        }
        for (interop::row_count y = 0; y < source.height(); ++y)
        {
            if (source.block(y).revision != screen_.block(y).revision)
            {
                dirty_virtual_rows_.push_back(history + y);
            }
        }
        std::sort(dirty_virtual_rows_.begin(), dirty_virtual_rows_.end());
        dirty_virtual_rows_.erase(std::unique(dirty_virtual_rows_.begin(), dirty_virtual_rows_.end()),
                                  dirty_virtual_rows_.end());
    }

    // cell 只存样式 id，镜像必须与源同表。
    if (screen_.styles().size() != source.styles().size())
    {
        screen_.styles() = source.styles();
    }

    // 图片表与 cells 中的 fragment id 必须保持同一套下标。
    screen_.images().synchronize_from(source.images());

    // 可见行：整屏只在滚动/切屏/viewport/尺寸变化时复制，其余只复制版本变化行。
    dirty_full_ = full;
    dirty_rows_.clear();
    if (full)
    {
        for (interop::row_count y = 0; y < height(); ++y)
        {
            screen_.block(y) = source.block(y);
        }
    }
    else
    {
        for (interop::row_count y = 0; y < height(); ++y)
        {
            if (source.block(y).revision == screen_.block(y).revision)
            {
                continue;
            }
            screen_.block(y) = source.block(y);
            dirty_rows_.push_back(y);
        }
    }

    const auto next_cursor_position = source.cursor_position();
    assert(width() == source.width() && height() == source.height());
    assert(history_size_ == source.history_size());
    assert(static_cast<std::size_t>(history_base_) + screen_.history_size() <= history_size_);
    const bool cursor_changed =
        screen_.cursor_position() != next_cursor_position || cursor_appearance_ != source_state.cursor();
    screen_.set_cursor_position(next_cursor_position);
    LOG2("mirror cursor source=(%d,%d) mirror=(%d,%d) size=%ux%u", next_cursor_position.x, next_cursor_position.y,
         screen_.cursor_x(), screen_.cursor_y(), static_cast<unsigned>(width()), static_cast<unsigned>(height()));
    cursor_appearance_ = source_state.cursor();
    const bool colors_changed = colors_ != source_state.colors;
    colors_ = source_state.colors;

    corehost::console::selection_range next_selection{};
    if (input.selection_override != nullptr && input.selection_override->active)
    {
        next_selection = *input.selection_override;
    }
    else if (source_state.selection().active)
    {
        const auto &selection = source_state.selection();
        const auto source_history = static_cast<interop::history_row_count>(source.history_size());
        next_selection = {.active = true,
                          .mode = selection.mode,
                          .anchor_x = selection.anchor_x,
                          .anchor_y = static_cast<interop::virtual_row_index>(selection.anchor_y + source_history),
                          .caret_x = selection.caret_x,
                          .caret_y = static_cast<interop::virtual_row_index>(selection.caret_y + source_history)};
    }
    const bool selection_changed = next_selection != selection_copy_;
    selection_copy_ = next_selection;

    // Client extent is sampled independently by the renderer worker. A
    // client-only size change is not a content or cursor change and must not
    // dirty rows or reset the blink origin.
    client_size_ = input.client_size;
    const bool focus_changed = focused_ != input.focused;
    focused_ = input.focused;
    alternate_active_ = source.alternate_active();

    return full || history_changed || !dirty_rows_.empty() || dirty_virtual_full_ || !dirty_virtual_rows_.empty() ||
           cursor_changed || colors_changed || selection_changed || focus_changed || alternate_changed || dpi_changed;
}

} // namespace corehost::window

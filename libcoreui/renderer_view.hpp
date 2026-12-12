#pragma once

#include "libconsolestate/console_state.hpp"
#include "libconsole/console_context.hpp"

#include "libscreen/image.hpp"
#include "libscreen/screen_buffer.hpp"
#include "libinterop/window_geometry.hpp"
#include "libinterop/render_geometry.hpp"
#include "utility/raw_buffer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace corehost::window
{

// Input: source image table.
// Output: target image table with matching fragment ids.
inline bool image_table_layout_matches(const screen::image_table &target, const screen::image_table &source) noexcept
{
    if (target.size() != source.size())
    {
        return false;
    }
    for (std::uint32_t id = 1; id < source.size(); ++id)
    {
        if (!(target.at(id) == source.at(id)))
        {
            return false;
        }
    }
    return true;
}

inline void rebuild_image_table(screen::image_table &target, const screen::image_table &source)
{
    target = screen::image_table{};
    for (std::uint32_t id = 1; id < source.size(); ++id)
    {
        const auto &fragment = source.at(id);
        const auto target_id = target.intern(fragment);
        assert(target_id == id);
        if (const auto *pixels = source.pixels(fragment.image_id); pixels != nullptr)
        {
            target.set_pixels(fragment.image_id, *pixels);
        }
    }
}

inline void update_image_pixels(screen::image_table &target, const screen::image_table &source)
{
    for (std::uint32_t id = 1; id < source.size(); ++id)
    {
        const auto &fragment = source.at(id);
        if (target.generation(fragment.image_id) == source.generation(fragment.image_id))
        {
            continue;
        }
        if (const auto *pixels = source.pixels(fragment.image_id); pixels != nullptr)
        {
            target.set_pixels(fragment.image_id, *pixels);
        }
    }
}

// Mirror the source image table into the renderer's screen buffer. Fragments
// and pixels stay in one table; no parallel fragment/generation vector.
inline void synchronize_images(screen::screen_buffer &target, const screen::image_table &source)
{
    auto &target_images = target.images();
    if (image_table_layout_matches(target_images, source))
    {
        update_image_pixels(target_images, source);
        return;
    }
    rebuild_image_table(target_images, source);
}

[[nodiscard]] inline bool same_cursor_appearance(const corehost::console::cursor_state &left,
                                                 const corehost::console::cursor_state &right) noexcept
{
    return left.style == right.style && left.size == right.size && left.visible == right.visible &&
           left.blinking == right.blinking && left.default_shape == right.default_shape;
}

[[nodiscard]] inline bool same_selection(const corehost::console::selection_range &left,
                                         const corehost::console::selection_range &right) noexcept
{
    return left.active == right.active && left.mode == right.mode && left.anchor_x == right.anchor_x &&
           left.anchor_y == right.anchor_y && left.caret_x == right.caret_x && left.caret_y == right.caret_y;
}

// 一次拉取所需的全部输入。指针只在 sync_from() 期间有效；调用方必须持有
// 控制台锁，并负责在此之前把它自己的变化标志（滚动/切屏/viewport/清历史）
// 折算成这里的布尔值。
struct renderer_sync_input
{
    screen::screen_buffer *screen{};
    corehost::console::console_state *state{};
    bool force_full{};
    bool scrollback_cleared{};
    std::u16string_view composition;
    bool focused{};
    interop::window_extent client_size{};
    const corehost::console::selection_range *selection_override{};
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

    void set_alternate_active(bool active) noexcept
    {
        alternate_active_ = active;
    }

    [[nodiscard]] const corehost::console::selection_range &selection() const noexcept
    {
        return selection_copy;
    }

    [[nodiscard]] screen::coord cursor_position() const noexcept
    {
        return screen_.cursor_position();
    }

    [[nodiscard]] const corehost::console::cursor_state &cursor_appearance() const noexcept
    {
        return cursor_appearance_;
    }

    [[nodiscard]] const screen::image_pixels *image_pixels(std::uint32_t image_id) const noexcept
    {
        return screen_.images().pixels(image_id);
    }

    [[nodiscard]] std::uint64_t image_generation(std::uint32_t image_id) const noexcept
    {
        return screen_.images().generation(image_id);
    }
    [[nodiscard]] bool selection_contains(std::size_t x, std::size_t y) const noexcept
    {
        return selection_copy.active && selection_copy.contains(x, y);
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
    [[nodiscard]] std::size_t history_size() const noexcept
    {
        return screen_.history_size();
    }

    [[nodiscard]] interop::scroll_render scroll_pixels() const noexcept
    {
        return scroll_pixels_;
    }

    [[nodiscard]] interop::render cell_width() const noexcept
    {
        return cell_width_;
    }

    [[nodiscard]] interop::render cell_height() const noexcept
    {
        return cell_height_;
    }

    [[nodiscard]] std::u16string_view ime_composition() const noexcept
    {
        return {composition_.data(), composition_.size()};
    }

    [[nodiscard]] bool has_focus() const noexcept
    {
        return focused_;
    }

    [[nodiscard]] bool scrollbar_hovered() const noexcept
    {
        return scrollbar_hovered_;
    }

    void set_scroll_row_height(interop::scroll_render value) noexcept
    {
        scroll_row_height_ = value > 0.0 ? value : 1.0;
    }

    void set_cell_metrics(interop::render width, interop::render height) noexcept
    {
        cell_width_ = width;
        cell_height_ = height;
    }

    void set_selection(std::size_t anchor_x, std::size_t anchor_y, std::size_t caret_x, std::size_t caret_y)
    {
        selection_copy = {.active = true,
                          .mode = corehost::console::selection_mode::block,
                          .anchor_x = interop::to_column_count(anchor_x),
                          .anchor_y = interop::to_virtual_row_index(anchor_y),
                          .caret_x = interop::to_column_count(caret_x),
                          .caret_y = interop::to_virtual_row_index(caret_y)};
    }

    void set_selection(const corehost::console::selection_range &value) noexcept
    {
        selection_copy = value;
    }

    [[nodiscard]] screen::cell cell_at_virtual(std::size_t y, std::size_t x) const
    {
        if (y < screen_.history_size())
        {
            const auto line = screen_.history_line(y);
            return x < line.size() ? line[x] : screen::cell::blank(screen::default_cell_style);
        }
        return screen_.at(x, y - screen_.history_size());
    }

    [[nodiscard]] std::span<const char16_t> cluster_at_virtual(std::size_t y, const screen::cell &value) const
    {
        if (y < screen_.history_size())
        {
            return screen_.history_cluster_of(y, value);
        }
        return screen_.cluster_of(y - screen_.history_size(), value);
    }
    void scroll_by_pixels(interop::scroll_render pixels) noexcept
    {
        const auto max = static_cast<interop::scroll_render>(history_size()) * scroll_row_height_;
        scroll_pixels_ = std::clamp(scroll_pixels_ + pixels, 0.0, max);
    }

    void set_scroll_pixels(interop::scroll_render pixels) noexcept
    {
        const auto max = static_cast<interop::scroll_render>(history_size()) * scroll_row_height_;
        scroll_pixels_ = std::clamp(pixels, 0.0, max);
    }

    void set_scrollbar_hovered(bool hovered) noexcept
    {
        scrollbar_hovered_ = hovered;
    }

    void resize(interop::cell_extent size)
    {
        screen_.resize(size, screen::default_cell_style);
    }

    // 持控制台锁调用：把源状态增量同步进本镜像（历史只追加、可见行按脏区
    // 复制、图片按 id 追加），并刷新渲染器自己的脏区记录。返回 true 表示
    // 有内容变化，调用方需要重建 quad。
    bool sync_from(const renderer_sync_input &input);

    bool copy_updates(std::vector<screen::row_block> &rows, screen::style_table &styles, bool all_rows = false)
    {
        styles = screen_.styles();
        if (rows.size() != screen_.height())
        {
            rows.resize(screen_.height());
        }
        if (dirty_full || all_rows)
        {
            for (std::size_t y = 0; y < screen_.height(); ++y)
            {
                rows[y] = screen_.block(y);
            }
            return true;
        }
        for (const auto y : dirty_rows)
        {
            if (y < rows.size())
            {
                rows[y] = screen_.block(y);
            }
        }
        return !dirty_rows.empty();
    }

    void copy_scrolled_rows(std::size_t whole, std::vector<screen::row_block> &rows, screen::style_table &styles,
                            std::size_t extra_rows = 0)
    {
        styles = screen_.styles();
        const auto history = screen_.history_size();
        const auto start = history - std::min(whole, history);
        const auto output_rows = screen_.height() + extra_rows;
        rows.resize(output_rows);
        for (std::size_t y = 0; y < output_rows; ++y)
        {
            const auto virtual_y = start + y;
            if (virtual_y < history)
            {
                rows[y] = screen_.copy_history_row(virtual_y);
                continue;
            }

            const auto screen_y = virtual_y - history;
            if (screen_y < screen_.height())
            {
                rows[y] = screen_.block(screen_y);
                continue;
            }

            // The extra partial-scroll row can be past the end of the source
            // when the viewport is scrolled to the bottom. Do not leave stale
            // glyphs at a valid-looking position.
            rows[y].cells.assign(screen_.width(), screen::cell{});
            rows[y].state = {};
            rows[y].graphemes.clear();
        }
    }

    corehost::console::cursor_state cursor_appearance_;
    corehost::console::selection_range selection_copy;
    utility::raw_u16buffer composition_;
    std::vector<interop::row_count> dirty_rows;
    bool dirty_full{true};
    bool focused_{};
    interop::window_extent client_size_{};
    interop::scroll_render scroll_pixels_{};
    interop::render cell_width_{1.0f};
    interop::render cell_height_{1.0f};
    bool scrollbar_hovered_{};
    interop::scroll_render scroll_row_height_{1.0};

  private:
    screen::screen_buffer screen_;
    // The mirror always keeps its main page as the copy target. The source
    // alternate-page state is therefore tracked separately; using
    // screen_.alternate_active() here would require switching the mirror page
    // and auditing its history/scroll behavior.
    bool alternate_active_{};
    std::size_t history_appended_{};
};

[[nodiscard]] inline bool renderer_view::sync_from(const renderer_sync_input &input)
{
    auto &source = *input.screen;
    auto &source_state = *input.state;

    bool full = input.force_full;

    if (width() != source.width() || height() != source.height())
    {
        // The mirror is a snapshot, not a second console. Reflowing its old
        // history+viewport here and then appending the source's post-resize
        // history can put the same row in both history and the viewport.
        // Recreate it at the source size and copy the authoritative rows below.
        const auto history_limit = screen_.history_limit();
        screen_ = screen::screen_buffer{interop::cell_extent{source.width(), source.height()}, history_limit};
        history_appended_ = 0;
        full = true;
    }

    if (screen_.history_limit() != source.history_limit())
    {
        screen_.set_history_limit(source.history_limit());
    }

    // 历史只追加：源历史变短（清屏/裁剪）时整体重建，避免镜像与源错位。
    // 重建本身是一次可见内容变化（用户可能正滚动在历史里），必须上报。
    const auto history = source.history_size();
    bool history_rebuilt = false;
    if (input.scrollback_cleared || history < history_appended_)
    {
        screen_.clear_history();
        history_appended_ = 0;
        history_rebuilt = true;
    }
    for (auto index = history_appended_; index < history; ++index)
    {
        screen_.append_history(source.copy_history_row(index));
    }
    history_appended_ = history;

    // cell 只存样式 id，镜像必须与源同表。
    if (screen_.styles().size() != source.styles().size())
    {
        screen_.styles() = source.styles();
    }

    // 图片表与 cells 中的 fragment id 必须保持同一套下标。
    synchronize_images(screen_, source.images());

    // 可见行：整屏只在滚动/切屏/viewport/尺寸变化时复制，其余只复制脏行。
    dirty_full = full;
    dirty_rows.clear();
    if (full)
    {
        for (std::size_t y = 0; y < height(); ++y)
        {
            screen_.block(y) = source.block(y);
        }
    }
    else
    {
        for (std::size_t y = 0; y < height(); ++y)
        {
            if (!source.row_damaged(y))
            {
                continue;
            }
            screen_.block(y) = source.block(y);
            dirty_rows.push_back(interop::to_row_count(y));
        }
    }

    const auto next_cursor_position = source.cursor_position();
    assert(width() == source.width() && height() == source.height());
    assert(screen_.history_size() == source.history_size());
    const bool cursor_changed = screen_.cursor_position() != next_cursor_position ||
                                !same_cursor_appearance(cursor_appearance_, source_state.cursor());
    screen_.set_cursor_position(next_cursor_position);
    LOG2("mirror cursor source=(%d,%d) mirror=(%d,%d) size=%zux%zu", next_cursor_position.x, next_cursor_position.y,
         screen_.cursor_x(), screen_.cursor_y(), width(), height());
    cursor_appearance_ = source_state.cursor();

    corehost::console::selection_range next_selection{};
    if (input.selection_override != nullptr && input.selection_override->active)
    {
        next_selection = *input.selection_override;
    }
    else if (source_state.selection().active)
    {
        const auto &selection = source_state.selection();
        const auto source_history = source.history_size();
        next_selection = {.active = true,
                          .mode = selection.mode,
                          .anchor_x = selection.anchor_x,
                          .anchor_y = interop::to_virtual_row_index(selection.anchor_y + source_history),
                          .caret_x = selection.caret_x,
                          .caret_y = interop::to_virtual_row_index(selection.caret_y + source_history)};
    }
    const bool selection_changed = !same_selection(next_selection, selection_copy);
    selection_copy = next_selection;

    const bool client_changed = client_size_ != input.client_size;
    client_size_ = input.client_size;
    const bool composition_changed = std::u16string_view{composition_.data(), composition_.size()} != input.composition;
    composition_.resize(input.composition.size());
    std::copy(input.composition.begin(), input.composition.end(), composition_.begin());
    const bool focus_changed = focused_ != input.focused;
    focused_ = input.focused;
    const bool alternate_changed = alternate_active_ != source.alternate_active();
    alternate_active_ = source.alternate_active();

    return full || history_rebuilt || !dirty_rows.empty() || cursor_changed || selection_changed ||
           composition_changed || focus_changed || alternate_changed || client_changed;
}

[[nodiscard]] inline renderer_view capture_renderer_view(
    corehost::console::console_context &source, std::u16string_view composition = {}, bool focused = false,
    const corehost::console::selection_range *selection_override = nullptr)
{
    renderer_view view{source.screen().buffer_size()};
    view.dirty_full = source.screen().alternate_active() || source.screen().has_pending_scroll();
    if (!view.dirty_full)
    {
        for (std::size_t y = 0; y < source.screen().height(); ++y)
        {
            if (source.screen().row_damaged(y))
                view.dirty_rows.push_back(interop::to_row_count(y));
        }
    }
    view.set_alternate_active(source.screen().alternate_active());
    view.buffer().resize(interop::cell_extent{view.width(), view.height()}, source.state().default_style);
    view.buffer().styles() = source.screen().styles();
    view.buffer().set_history_limit(source.screen().history_limit());
    for (std::size_t index = 0; index < source.screen().history_size(); ++index)
    {
        view.buffer().append_history(source.screen().copy_history_row(index));
    }
    synchronize_images(view.buffer(), source.screen().images());

    for (std::size_t y = 0; y < view.height(); ++y)
    {
        view.buffer().block(y) = source.screen().block(y);
    }

    view.buffer().set_cursor_position(source.screen().cursor_position());
    view.cursor_appearance_ = source.state().cursor();
    if (selection_override != nullptr && selection_override->active)
    {
        view.selection_copy = *selection_override;
    }
    else if (source.state().selection().active)
    {
        const auto &selection = source.state().selection();
        const auto history = source.screen().history_size();
        view.selection_copy = {.active = true,
                               .mode = selection.mode,
                               .anchor_x = selection.anchor_x,
                               .anchor_y = interop::to_virtual_row_index(selection.anchor_y + history),
                               .caret_x = selection.caret_x,
                               .caret_y = interop::to_virtual_row_index(selection.caret_y + history)};
    }
    else
    {
        view.selection_copy = {};
    }
    view.composition_.resize(composition.size());
    std::copy(composition.begin(), composition.end(), view.composition_.begin());
    view.focused_ = focused;
    return view;
}

} // namespace corehost::window

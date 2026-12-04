#pragma once

#include "console_state.hpp"
#include "console_kernel.hpp"

#include "image.hpp"
#include "screen_buffer.hpp"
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

struct renderer_cell
{
    screen::cell value;
    utility::raw_u16buffer cluster;
};

struct renderer_row
{
    std::vector<renderer_cell> cells;
};

// 渲染器需要的图片条目：只保留 fragment 与 generation。像素本身存在
// screen_.images() 里（pixels() 按 image_id 索引），这里再存一份既不会更省，
// 也会和那张表不同步。
struct renderer_image
{
    screen::image_fragment fragment;
    std::uint64_t generation{};
};

// 渲染器需要的位置 + 外观组合。位置由 screen_buffer 持有，外观由
// console_state 持有，快照时把两者合成一份交给渲染线程。
struct renderer_cursor
{
    screen::coord position;
    corehost::console::cursor_state appearance;
};

[[nodiscard]] inline bool same_cursor(const renderer_cursor &left, const renderer_cursor &right) noexcept
{
    return left.position == right.position && left.appearance.style == right.appearance.style &&
           left.appearance.size == right.appearance.size && left.appearance.visible == right.appearance.visible &&
           left.appearance.blinking == right.appearance.blinking &&
           left.appearance.default_shape == right.appearance.default_shape;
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
    std::uint32_t client_width{};
    std::uint32_t client_height{};
    const corehost::console::selection_range *selection_override{};
};

// Complete renderer snapshot. It owns a screen/state copy so render_worker can
// be instantiated without console&; scroll/resize are model state, not calls
// back into the console.
class renderer_view
{
  public:
    renderer_view(std::size_t width, std::size_t height) : width{width}, height{height}, screen_{width, height}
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
        return id < images.size() ? &images[id].fragment : nullptr;
    }

    [[nodiscard]] std::uint32_t client_width() const noexcept
    {
        return client_width_;
    }

    [[nodiscard]] std::uint32_t client_height() const noexcept
    {
        return client_height_;
    }
    [[nodiscard]] std::size_t history_size() const noexcept
    {
        return screen_.history_size();
    }

    [[nodiscard]] double scroll_pixels() const noexcept
    {
        return scroll_pixels_;
    }

    [[nodiscard]] float cell_width() const noexcept
    {
        return cell_width_;
    }

    [[nodiscard]] float cell_height() const noexcept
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

    void set_scroll_row_height(float value) noexcept
    {
        scroll_row_height_ = value > 0.0f ? value : 1.0f;
    }

    void set_cell_metrics(float width, float height) noexcept
    {
        cell_width_ = width;
        cell_height_ = height;
    }

    void set_selection(std::size_t anchor_x, std::size_t anchor_y, std::size_t caret_x, std::size_t caret_y)
    {
        selection_copy = {.active = true,
                          .mode = corehost::console::selection_mode::block,
                          .anchor_x = anchor_x,
                          .anchor_y = anchor_y,
                          .caret_x = caret_x,
                          .caret_y = caret_y};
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
    void scroll_by_pixels(double pixels) noexcept
    {
        const auto max = static_cast<double>(history_size()) * scroll_row_height_;
        scroll_pixels_ = std::clamp(scroll_pixels_ + pixels, 0.0, max);
    }

    void set_scroll_pixels(double pixels) noexcept
    {
        const auto max = static_cast<double>(history_size()) * scroll_row_height_;
        scroll_pixels_ = std::clamp(pixels, 0.0, max);
    }

    void set_scrollbar_hovered(bool hovered) noexcept
    {
        scrollbar_hovered_ = hovered;
    }

    void resize(std::size_t new_width, std::size_t new_height)
    {
        screen_.resize(new_width, new_height, screen::default_cell_style);
        width = new_width;
        height = new_height;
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
        if (rows.size() != output_rows)
        {
            rows.resize(output_rows);
        }
        for (std::size_t y = 0; y < output_rows; ++y)
        {
            const auto virtual_y = start + y;
            if (virtual_y < history)
            {
                const auto line = screen_.history_line(virtual_y);
                rows[y].cells.assign(line.begin(), line.end());
                rows[y].state.flags = screen_.history_flags(virtual_y);
                rows[y].state.command_exit_code =
                    screen_.history_command_exit_code(virtual_y).value_or(screen::no_command_exit_code);
                rows[y].graphemes = screen_.history_graphemes(virtual_y);
            }
            else
            {
                const auto screen_y = virtual_y - history;
                if (screen_y < screen_.height())
                {
                    rows[y] = screen_.block(screen_y);
                }
            }
        }
    }

    std::size_t width{};
    std::size_t height{};
    std::vector<renderer_row> rows;
    std::vector<renderer_image> images;
    renderer_cursor cursor;
    corehost::console::selection_range selection_copy;
    utility::raw_u16buffer composition_;
    std::vector<std::size_t> dirty_rows;
    bool dirty_full{true};
    bool focused_{};
    std::uint32_t client_width_{};
    std::uint32_t client_height_{};
    double scroll_pixels_{};
    float cell_width_{1.0f};
    float cell_height_{1.0f};
    bool scrollbar_hovered_{};
    float scroll_row_height_{1.0f};

  private:
    screen::screen_buffer screen_;
    bool alternate_active_{};
    std::size_t history_appended_{};
};

[[nodiscard]] inline bool renderer_view::sync_from(const renderer_sync_input &input)
{
    auto &source = *input.screen;
    auto &source_state = *input.state;

    bool full = input.force_full;

    if (width != source.width() || height != source.height())
    {
        resize(source.width(), source.height());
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

    // 图片表按整表重建（图片数量很少且只在新增图片时发生）。
    auto &source_images = source.images();
    if (images.size() != source_images.size())
    {
        images.clear();
        // 用默认构造重置，不要写 `= {}`：image_table 的 fragments_ 默认就带一个
        // 占位元素（下标 0），而 `= {}` 走聚合赋值会把 fragments_ 变成空表、ids_
        // 却还留着旧内容，于是后续 intern 分配到的下标与源表错位——单元格里存的
        // 是源表下标，镜像按同一个下标去查会拿到占位 fragment（image_id == 0），
        // 图片因此永远画不出来。
        screen_.images() = screen::image_table{};
        images.push_back(renderer_image{});
        for (std::uint32_t id = 1; id < source_images.size(); ++id)
        {
            renderer_image image;
            image.fragment = source_images.at(id);
            image.generation = source_images.generation(id);
            const auto target_id = screen_.images().intern(image.fragment);
            // 下标必须与源表一一对应：单元格里保存的是源表下标，镜像表一旦错位，
            // 按同一下标去查就会拿到占位 fragment（image_id == 0），图片画不出来。
            assert(target_id == id);
            // 像素表的键是 fragment.image_id（vtstate 的 set_pixels 就用自己的
            // image_id），不是表下标。
            if (const auto *pixels = source_images.pixels(id); pixels != nullptr)
            {
                screen_.images().set_pixels(image.fragment.image_id, *pixels);
            }
            images.push_back(std::move(image));
        }
    }

    // 可见行：整屏只在滚动/切屏/viewport/尺寸变化时复制，其余只复制脏行。
    dirty_full = full;
    dirty_rows.clear();
    if (full)
    {
        for (std::size_t y = 0; y < height; ++y)
        {
            screen_.block(y) = source.block(y);
        }
    }
    else
    {
        for (std::size_t y = 0; y < height; ++y)
        {
            if (!source.row_damaged(y))
            {
                continue;
            }
            screen_.block(y) = source.block(y);
            dirty_rows.push_back(y);
        }
    }

    const renderer_cursor next_cursor{source.cursor_position(), source_state.cursor()};
    const bool cursor_changed = !same_cursor(next_cursor, cursor);
    cursor = next_cursor;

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
                          .anchor_y = selection.anchor_y + source_history,
                          .caret_x = selection.caret_x,
                          .caret_y = selection.caret_y + source_history};
    }
    const bool selection_changed = !same_selection(next_selection, selection_copy);
    selection_copy = next_selection;

    const bool client_changed = client_width_ != input.client_width || client_height_ != input.client_height;
    client_width_ = input.client_width;
    client_height_ = input.client_height;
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
    corehost::console::console_kernel &source, std::u16string_view composition = {}, bool focused = false,
    bool copy_rows = true, const corehost::console::selection_range *selection_override = nullptr)
{
    renderer_view view{source.screen().width(), source.screen().height()};
    view.dirty_full = source.screen().alternate_active() || source.screen().has_pending_scroll();
    if (!view.dirty_full)
    {
        for (std::size_t y = 0; y < source.screen().height(); ++y)
        {
            if (source.screen().row_damaged(y))
                view.dirty_rows.push_back(y);
        }
    }
    view.set_alternate_active(source.screen().alternate_active());
    view.buffer().resize(view.width, view.height, source.state().default_style);
    view.buffer().styles() = source.screen().styles();
    view.buffer().set_history_limit(source.screen().history_limit());
    for (std::size_t index = 0; index < source.screen().history_size(); ++index)
    {
        view.buffer().append_history(source.screen().copy_history_row(index));
    }
    const auto &image_table = source.screen().images();
    view.images.reserve(image_table.size());
    view.images.push_back(renderer_image{});
    for (std::uint32_t id = 1; id < image_table.size(); ++id)
    {
        renderer_image image;
        image.fragment = image_table.at(id);
        image.generation = image_table.generation(id);
        const auto target_id = view.buffer().images().intern(image.fragment);
        // 同上：下标要与源表对齐，像素键用 fragment.image_id。
        assert(target_id == id);
        if (const auto *pixels = image_table.pixels(id); pixels != nullptr)
        {
            view.buffer().images().set_pixels(image.fragment.image_id, *pixels);
        }
        view.images.push_back(std::move(image));
    }

    if (copy_rows)
    {
        view.rows.resize(view.height);
        for (auto &row : view.rows)
            row.cells.resize(view.width);
    }
    for (std::size_t y = 0; y < view.height; ++y)
    {
        for (std::size_t x = 0; x < view.width; ++x)
        {
            const auto &value = source.screen().at(x, y);
            renderer_cell *target = copy_rows ? &view.rows[y].cells[x] : nullptr;
            if (target != nullptr)
                target->value = value;
            if (value.has_image())
            {
                (void)view.buffer().write_image(x, y, value.image_fragment_id(), value.style(),
                                                static_cast<screen::cell_width>(value.width()), value.hyperlink(),
                                                value.flags());
                continue;
            }
            const auto cluster = source.screen().cluster_of(y, value);
            if (target != nullptr)
                target->cluster.assign(cluster.begin(), cluster.end());
            if (!cluster.empty())
            {
                (void)view.buffer().write_cluster(x, y, cluster, value.style(),
                                                  static_cast<screen::cell_width>(value.width()), value.hyperlink(),
                                                  value.flags());
            }
            else if (!value.is_blank())
            {
                (void)view.buffer().write_scalar(x, y, value.primary(), value.style(),
                                                 static_cast<screen::cell_width>(value.width()), value.hyperlink(),
                                                 value.flags());
            }
        }
    }

    view.cursor = renderer_cursor{source.screen().cursor_position(), source.state().cursor()};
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
                               .anchor_y = selection.anchor_y + history,
                               .caret_x = selection.caret_x,
                               .caret_y = selection.caret_y + history};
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

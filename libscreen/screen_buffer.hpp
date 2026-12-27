#pragma once

#include "cell.hpp"
#include "libinterop/cell_geometry.hpp"
#include "libinterop/window_geometry_calculations.hpp"
#include "libinterop/virtual_geometry.hpp"
#include "geometry.hpp"
#include "grapheme_store.hpp"
#include "hyperlink.hpp"
#include "image.hpp"
#include "legacy_projection.hpp"
#include "text_writer.hpp"
#include "utility/log.hpp"
#include "style.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include "deque.hpp"
#include <flat_map>
#include <limits>
#include <utility>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace corehost::screen
{

// F's locked history-window top: 0 means unlocked; otherwise the value is
// (zero-based top row offset from history top) + 1. Keeping the sentinel 0
// allows a locked window at history top to be represented without ambiguity.
using history_view_top = interop::history_row_count;
// Monotonic id for full/partial history layout changes.
using history_layout_generation_value = std::uint64_t;
// Monotonic id for history reflow/rebuild operations (not ordinary append/trim).
using history_reflow_generation_value = std::uint64_t;
// Monotonic source-row revision for history row insertion/reflow.
using history_row_revision_value = std::uint64_t;

// Row-level attributes that cannot be represented per cell. Flags occupy
// contiguous bits; unused high bits remain available for future row attributes.
enum class line_flag : std::uint16_t
{
    none = 0,
    wrapped = 1u << 0,
    wrap = 1u << 1,
    double_width = 1u << 2,
    double_height_top = 1u << 3,
    double_height_bottom = 1u << 4,
    command_end = 1u << 5,
    prompt_end = 1u << 6,
    command_start = 1u << 7,
    command_executed = 1u << 8,
    // Transient page damage, not a VT line attribute; stripped on history copy.
    dirty = 1u << 9,
};

using line_flags = std::uint16_t;

namespace line_flag_ops
{
constexpr line_flags raw(line_flag value) noexcept
{
    return static_cast<line_flags>(value);
}

constexpr line_flags combine(line_flags left, line_flags right) noexcept
{
    return static_cast<line_flags>(left | right);
}

constexpr bool has(line_flags value, line_flag flag) noexcept
{
    return (value & raw(flag)) != 0;
}

constexpr line_flags without(line_flags value, line_flag flag) noexcept
{
    return static_cast<line_flags>(value & ~raw(flag));
}
} // namespace line_flag_ops

// Platform-neutral CHAR_INFO analogue: UTF-16 character plus legacy Win32
// attributes. The conversion to/from CHAR_INFO belongs at the API boundary.
struct legacy_cell
{
    char16_t character{u' '};
    std::uint16_t attributes{0x07};
};

inline constexpr std::int32_t no_command_exit_code = std::numeric_limits<std::int32_t>::min();

struct row_state
{
    line_flags flags{};
    interop::compact_column_count used_columns{};
    std::int32_t command_exit_code{no_command_exit_code};
};

// History rows need the same flags/used-column/exit fields as active rows.
// Damage is a bit in flags, so the layouts are identical and both use
// row_state; strip the dirty bit when moving a row into scrollback.

using cell_vector = std::vector<cell>;

// Replaces row storage with blank cells. The default fill style keeps blank
// cells all-zero by letting the vector default-initialize them.
inline void reset_cells(cell_vector &cells, std::size_t columns, cell_style fill_style)
{
    if (fill_style == default_cell_style)
    {
        cells.clear();
        cells.resize(columns);
    }
    else
    {
        cells.assign(columns, cell::blank(fill_style));
    }
}

struct row_block
{
    cell_vector cells;
    row_state state;
    grapheme_store graphemes;
    // Monotonic source-row revision. It is copied into renderer mirrors so a
    // read-only pull can detect every row change without consuming damage
    // flags. This is independent of row_state.flags.dirty: the renderer never
    // consumes source damage, and clear_damage() does not advance revision.
    std::uint64_t revision{};

    // Clears cell content and row state while preserving the source revision.
    void reset(interop::column_count columns, cell_style fill_style = default_cell_style)
    {
        reset_cells(cells, static_cast<std::size_t>(columns), fill_style);
        state = {};
        graphemes.clear();
    }

    // Row-owned text view for the cell at x: cluster cells resolve through the
    // row grapheme store; scalar/blank cells expose the stored UTF-16 unit.
    [[nodiscard]] std::u16string_view text_of(std::size_t x) const noexcept
    {
        assert(x < cells.size());
        const auto &value = cells[x];
        if (value.is_blank())
        {
            return u" ";
        }
        if (value.has_cluster())
        {
            const auto cluster = graphemes.view(grapheme_store::ref{value.offset(), value.length()});
            return {cluster.data(), cluster.size()};
        }
        return {&value.primary_, 1};
    }
};

static_assert(sizeof(row_state) == 8);

// Page rows are independently owned row blocks in a bizwen::deque. This keeps
// a row contiguous for span/CHAR_INFO projection while allowing O(1) row moves
// into history without copying 16B cells.
class page
{
  public:
    using row_iterator = bizwen::deque<row_block>::iterator;
    using const_row_iterator = bizwen::deque<row_block>::const_iterator;

    page(interop::cell_extent size, cell_style fill_style = default_cell_style);

    [[nodiscard]] interop::column_count width() const noexcept
    {
        return width_;
    }

    [[nodiscard]] interop::row_count height() const noexcept
    {
        return height_;
    }

    [[nodiscard]] cell &at(std::size_t x, std::size_t y) noexcept
    {
        assert(x < width_ && y < height_);
        assert(rows_[y].cells.size() == width_);
        return rows_[y].cells[x];
    }

    [[nodiscard]] const cell &at(std::size_t x, std::size_t y) const noexcept
    {
        assert(x < width_ && y < height_);
        assert(rows_[y].cells.size() == width_);
        return rows_[y].cells[x];
    }

    [[nodiscard]] std::span<cell> row_cells(std::size_t y) noexcept
    {
        assert(y < height_);
        assert(rows_[y].cells.size() == width_);
        return std::span<cell>{rows_[y].cells};
    }

    [[nodiscard]] std::span<const cell> row_cells(std::size_t y) const noexcept
    {
        assert(y < height_);
        assert(rows_[y].cells.size() == width_);
        return std::span<const cell>{rows_[y].cells};
    }

    [[nodiscard]] row_state &row(std::size_t y) noexcept
    {
        assert(y < height_);
        return rows_[y].state;
    }

    [[nodiscard]] const row_state &row(std::size_t y) const noexcept
    {
        assert(y < height_);
        return rows_[y].state;
    }

    [[nodiscard]] bool has_damage() const noexcept
    {
        return damage_active_;
    }

    [[nodiscard]] bool full_damage() const noexcept
    {
        return full_damage_;
    }

    [[nodiscard]] row_block &block(std::size_t y) noexcept
    {
        assert(y < height_);
        return rows_[y];
    }

    [[nodiscard]] const row_block &block(std::size_t y) const noexcept
    {
        assert(y < height_);
        return rows_[y];
    }

    [[nodiscard]] row_block &front_row() noexcept
    {
        assert(rows_.size() == height_);
        return rows_.front();
    }

    [[nodiscard]] const row_block &front_row() const noexcept
    {
        assert(rows_.size() == height_);
        return rows_.front();
    }

    [[nodiscard]] row_iterator row_begin() noexcept
    {
        return rows_.begin();
    }

    [[nodiscard]] row_iterator row_end() noexcept
    {
        return rows_.end();
    }

    [[nodiscard]] const_row_iterator row_begin() const noexcept
    {
        return rows_.begin();
    }

    [[nodiscard]] const_row_iterator row_end() const noexcept
    {
        return rows_.end();
    }

    [[nodiscard]] grapheme_store &graphemes(std::size_t y) noexcept
    {
        assert(y < height_);
        return rows_[y].graphemes;
    }

    [[nodiscard]] const grapheme_store &graphemes(std::size_t y) const noexcept
    {
        assert(y < height_);
        return rows_[y].graphemes;
    }

    void clear(cell_style fill_style)
    {
        reset_rows(0, rows_.size(), fill_style);
        mark_all_dirty();
    }

    void erase_front() noexcept
    {
        assert(rows_.size() == height_);
        rows_.pop_front();
    }

    void push_blank(cell_style fill_style)
    {
        assert(rows_.size() + 1 == height_);
        row_block row;
        row.reset(width_, fill_style);
        row.revision = ++revision_;
        rows_.push_back(std::move(row));
    }

    void push_row(cell_vector &&cells)
    {
        assert(rows_.size() + 1 == height_);
        assert(cells.size() == width_);
        row_block row{std::move(cells), row_state{}, {}};
        row.revision = ++revision_;
        rows_.push_back(std::move(row));
    }

    void mark_dirty(std::size_t y) noexcept;
    void mark_dirty(row_block &row) noexcept;
    void mark_used(std::size_t y, std::size_t end) noexcept;
    void mark_used(row_block &row, std::size_t end) noexcept;
    void clear_damage() noexcept;
    void mark_all_dirty() noexcept;
    void reset(interop::cell_extent size, cell_style fill_style);
    void install_rows(interop::cell_extent size, cell_style fill_style, bizwen::deque<row_block> &rows,
                      std::size_t active_rows);
    void resize_preserve_bottom(interop::cell_extent size, cell_style fill_style);

  private:
    void set_row_count(std::size_t count);
    void reset_rows(std::size_t first, std::size_t last, cell_style fill_style);
    void resize_row_width(row_block &row, std::size_t old_width, std::size_t new_width, cell_style fill_style);
    void resize_rows_width(std::size_t first_row, std::size_t old_width, std::size_t new_width, cell_style fill_style);
    interop::column_count width_{};
    interop::row_count height_{};
    bool damage_active_{};
    bool full_damage_{};
    std::uint64_t revision_{};
    bizwen::deque<row_block> rows_;
};

class screen_buffer
{
  public:
    using line = cell_vector;

    screen_buffer(interop::cell_extent size, std::size_t history_limit = 1000);

    [[nodiscard]] interop::column_count width() const noexcept
    {
        return width_;
    }

    [[nodiscard]] interop::cell_extent buffer_size() const noexcept
    {
        return {width_, height_};
    }

    // 光标位置属于屏幕：它始终以本页的 cells 为坐标系，并被本页尺寸约束。
    // 显示效果（形状/可见性/闪烁）属于 console 策略，不在这里。
    [[nodiscard]] coord cursor_position() const noexcept
    {
        return cursor_;
    }

    [[nodiscard]] std::size_t cursor_x() const noexcept
    {
        return static_cast<std::size_t>(cursor_.x);
    }

    [[nodiscard]] std::size_t cursor_y() const noexcept
    {
        return static_cast<std::size_t>(cursor_.y);
    }

    // 把光标定位到给定坐标，越界部分夹到本页范围内。
    void set_cursor_position(coord position) noexcept
    {
        cursor_ = coord{std::clamp<std::int32_t>(position.x, 0, width_ - 1),
                        std::clamp<std::int32_t>(position.y, 0, height_ - 1)};
    }

    void set_cursor_position(std::size_t x, std::size_t y) noexcept
    {
        set_cursor_position(coord{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)});
    }

    [[nodiscard]] coord viewport_origin() const noexcept
    {
        return view_.origin();
    }

    [[nodiscard]] interop::cell_extent viewport_size() const noexcept
    {
        return view_.size();
    }

    [[nodiscard]] viewport &view() noexcept
    {
        return view_;
    }

    [[nodiscard]] const viewport &view() const noexcept
    {
        return view_;
    }

    void set_viewport(interop::cell_rect area) noexcept
    {
        (void)view_.set_rect(area, buffer_size());
    }

    [[nodiscard]] bool snap_viewport_to_cursor(coord cursor) noexcept
    {
        return view_.snap_to_cursor(cursor, buffer_size());
    }

    [[nodiscard]] interop::row_count height() const noexcept
    {
        return height_;
    }

    [[nodiscard]] const cell &at(std::size_t x, std::size_t y) const noexcept;
    [[nodiscard]] std::optional<cell> try_at(coord position) const noexcept;
    [[nodiscard]] char_info char_info_at(coord position) const noexcept;
    [[nodiscard]] std::span<cell> row_cells(std::size_t y) noexcept;
    [[nodiscard]] std::span<const cell> row_cells(std::size_t y) const noexcept;
    // 整行可写视图。渲染器的镜像用它把源行整体复制过来（cells + graphemes +
    // 行状态一次复制），避免逐 cell 走写入 API。
    [[nodiscard]] row_block &block(std::size_t y) noexcept;
    [[nodiscard]] const row_block &block(std::size_t y) const noexcept;
    [[nodiscard]] row_state &row(std::size_t y) noexcept;
    [[nodiscard]] const row_state &row(std::size_t y) const noexcept;

    [[nodiscard]] line_flags flags(std::size_t y) const noexcept;
    void set_flags(std::size_t y, line_flags value) noexcept;
    void add_flags(std::size_t y, line_flag value) noexcept;
    void remove_flags(std::size_t y, line_flag value) noexcept;
    [[nodiscard]] bool has_flag(std::size_t y, line_flag value) const noexcept;
    [[nodiscard]] bool is_double_width(std::size_t y) const noexcept;
    [[nodiscard]] bool is_double_height_top(std::size_t y) const noexcept;
    [[nodiscard]] bool is_double_height_bottom(std::size_t y) const noexcept;
    void set_command_exit_code(std::size_t y, std::int32_t code) noexcept;
    void clear_command_exit_code(std::size_t y) noexcept;
    [[nodiscard]] std::optional<std::int32_t> command_exit_code(std::size_t y) const noexcept;

    // Writes a single UTF-16 code unit. width=wide reserves x+1 as a tail.
    // Returns false when the write would escape the page or the grapheme store
    // cannot accept the cluster.
    [[nodiscard]] bool write_scalar(std::size_t x, std::size_t y, char16_t primary,
                                    cell_style style = default_cell_style, cell_width width = cell_width::narrow,
                                    cell_hyperlink hyperlink = no_cell_hyperlink, cell_flags flags = cell_flags::none);
    [[nodiscard]] bool write_wide_scalar(std::size_t x, std::size_t y, char16_t primary, cell_style style,
                                         cell_hyperlink hyperlink, cell_flags flags = cell_flags::none);
    // Writes printable ASCII cells without re-selecting the page or checking
    // bounds per cell. Stops at the end of the row.
    std::size_t write_ascii(std::size_t x, std::size_t y, std::u16string_view text, cell_style style,
                            cell_hyperlink hyperlink, cell_flags flags = cell_flags::none);

    // Writes a complete UTF-16 cluster, including its primary. The stored cell
    // primary is U+FFFD and offset/length point into graphemes().
    [[nodiscard]] bool write_cluster(std::size_t x, std::size_t y, std::span<const char16_t> cluster,
                                     cell_style style = default_cell_style, cell_width width = cell_width::narrow,
                                     cell_hyperlink hyperlink = no_cell_hyperlink, cell_flags flags = cell_flags::none);

    // Converts a Unicode scalar to one UTF-16 unit or a surrogate-pair cluster.
    // Invalid scalars are normalized to U+FFFD. The caller owns column width.
    [[nodiscard]] bool write_codepoint(std::size_t x, std::size_t y, char32_t codepoint,
                                       cell_style style = default_cell_style, cell_width width = cell_width::narrow,
                                       cell_hyperlink hyperlink = no_cell_hyperlink,
                                       cell_flags flags = cell_flags::none);

    // Appends the complete glyph at x as UTF-16. A trailing cell resolves to its
    // leading cell. Blank/background cells produce one space.
    template <typename String>
    void glyph_at_into(std::size_t x, std::size_t y, String &result) const;

    // First Unicode scalar of the glyph at x. Surrogate pairs are decoded.
    [[nodiscard]] char32_t codepoint_at(std::size_t x, std::size_t y) const;

    // Column width of the glyph at x: 0 for a trailing half, 2 for a wide head.
    [[nodiscard]] int glyph_width(std::size_t x, std::size_t y) const;

    [[nodiscard]] bool is_trailing(std::size_t x, std::size_t y) const;

    [[nodiscard]] std::size_t used_columns(std::size_t y) const;

    // Appends the visible row text, skipping trailing wide-cell columns.
    template <typename String>
    void line_text_into(std::size_t y, String &result) const;

    [[nodiscard]] legacy_cell legacy_at(std::size_t x, std::size_t y) const;

    // Convenience path for Console API writes that only carry a legacy WORD.
    [[nodiscard]] bool write_legacy_scalar(std::size_t x, std::size_t y, char16_t primary, std::uint16_t attributes,
                                           cell_width width = cell_width::narrow);

    // Writes an image-fragment cell. The fragment metadata lives in images();
    // rasterization/decoding is a renderer responsibility.
    [[nodiscard]] bool write_image(std::size_t x, std::size_t y, std::uint32_t fragment,
                                   cell_style style = default_cell_style, cell_width width = cell_width::narrow,
                                   cell_hyperlink hyperlink = no_cell_hyperlink, cell_flags flags = cell_flags::none);

    // Low-level write with wide-cell cleanup. The caller owns cluster allocation
    // for complex cells.
    void write_cell(std::size_t x, std::size_t y, cell value, bool mark_damage = true);

    // Fills a validated run of one-column ASCII units. A unit whose target is
    // not already a plain narrow cell still goes through write_cell so wide
    // overrides keep the scalar path semantics.
    void write_ascii_run(std::size_t x, std::size_t y, std::u16string_view text, cell_style style,
                         cell_hyperlink hyperlink, cell_flags flags = cell_flags::none);

    void fill_rect(interop::cell_rect area, cell value);
    // Erases only cells without protected_cell; protected cells and their
    // neighbors are left intact.
    void fill_rect_unprotected(interop::cell_rect area, cell value);
    void clear(cell_style style = default_cell_style);
    // Clears the active page. keep_cursor_row keeps the current row's content
    // at row 0 and preserves the cursor column; otherwise the cursor goes to 0,0.
    void clear_screen(cell_style style, bool keep_cursor_row) noexcept;

    // Console/CHAR_INFO boundary APIs. They clamp to the buffer and return the
    // number of cells actually processed; internal accessors still assert.
    [[nodiscard]] std::size_t read_char_info(interop::cell_rect area, std::span<char_info> out) const noexcept;
    [[nodiscard]] std::size_t write_char_info(interop::cell_rect area, std::span<const char_info> values) noexcept;
    [[nodiscard]] std::size_t read_char_info_abi(interop::cell_rect area,
                                                 std::span<interop::win32::char_info> out) const noexcept;
    [[nodiscard]] std::size_t write_char_info_abi(interop::cell_rect area,
                                                  std::span<const interop::win32::char_info> values) noexcept;
    [[nodiscard]] std::size_t read_chars(coord start, std::span<char16_t> out) const noexcept;
    [[nodiscard]] std::size_t read_attrs(coord start, std::span<std::uint16_t> out) const noexcept;
    [[nodiscard]] std::size_t write_chars(coord start, std::u16string_view text) noexcept;
    [[nodiscard]] std::size_t write_attrs(coord start, std::span<const std::uint16_t> attrs) noexcept;
    void fill_chars(interop::cell_rect area, char16_t character) noexcept;
    void fill_attrs(interop::cell_rect area, std::uint16_t attributes) noexcept;
    void set_attr(coord position, std::uint16_t attributes) noexcept;
    [[nodiscard]] cell_style style_for_attributes(std::uint16_t attributes);
    [[nodiscard]] std::uint16_t attr_at(coord position) const noexcept;

    struct text_write_result
    {
        std::size_t consumed{};
        bool row_end{};
        bool needs_scroll{};
    };

    text_write_result write_text_row_for(config::text_measurement measurement, bool ambiguous_is_wide,
                                         std::u16string_view text, std::span<const std::uint8_t> widths,
                                         cell_style style, bool wrap_at_eol = true,
                                         cell_hyperlink hyperlink = no_cell_hyperlink) noexcept;

    // Writes text and CR/LF at the screen cursor. Cursor movement and scrolling
    // stay inside screen_buffer; callers never fetch and restore the cursor.
    std::size_t write_text_lines(std::u16string_view text, config::text_measurement measurement, bool ambiguous_is_wide,
                                 cell_style style, bool wrap_at_eol, interop::row_count scroll_top,
                                 interop::row_count scroll_bottom, bool ascii,
                                 cell_hyperlink hyperlink = no_cell_hyperlink) noexcept;

    void save_cursor() noexcept;
    [[nodiscard]] bool restore_cursor() noexcept;
    void save_alternate_cursor() noexcept;
    [[nodiscard]] bool restore_alternate_cursor() noexcept;

    // Appends one complete line at the current cursor. If the cursor is not
    // at column zero, the current line is terminated first. Wrapping and
    // scrolling are handled here so callers do not need console_api.
    void append_line(std::u16string_view text, cell_style style, config::text_measurement measurement,
                     bool ambiguous_is_wide) noexcept;
    text_write_result write_console_text_row(std::u16string_view text, std::span<const std::uint8_t> widths,
                                             cell_style style, bool wrap_at_eol = true,
                                             cell_hyperlink hyperlink = no_cell_hyperlink) noexcept;
    text_write_result write_grapheme_text_row(std::u16string_view text, std::span<const std::uint8_t> widths,
                                              bool ambiguous_is_wide, cell_style style, bool wrap_at_eol = true,
                                              cell_hyperlink hyperlink = no_cell_hyperlink) noexcept;

    // Writes a run the parser already proved is plain ASCII: no control unit and
    // no surrogate, so every unit is its own one-column cluster. Bounds, wrapping
    // and damage bookkeeping follow write_text_row exactly; cells whose current
    // content is not a plain narrow cell still go through write_cell.
    text_write_result write_text_row_ascii(std::u16string_view text, cell_style style, bool wrap_at_eol = true,
                                           cell_hyperlink hyperlink = no_cell_hyperlink,
                                           cell_flags flags = cell_flags::none, bool insert_mode = false) noexcept;

    // Makes room for text at (x, y) by shifting [x, right) right. The caller
    // writes the inserted cells immediately afterwards.
    void insert_text_columns(std::size_t x, std::size_t y, std::size_t count, std::size_t right) noexcept;
    text_write_result write_wcswidth_text_row(std::u16string_view text, std::span<const std::uint8_t> widths,
                                              bool ambiguous_is_wide, cell_style style, bool wrap_at_eol = true,
                                              cell_hyperlink hyperlink = no_cell_hyperlink) noexcept;
    // Scalar writes use the primary overload; the string overload always writes a
    // complete UTF-16 cluster, even if it contains only one code unit.
    [[nodiscard]] bool write_glyph(coord position, char16_t primary, interop::column_count columns, cell_style style,
                                   cell_hyperlink hyperlink = no_cell_hyperlink,
                                   cell_flags flags = cell_flags::none) noexcept;
    [[nodiscard]] bool write_glyph(coord position, std::u16string_view glyph, interop::column_count columns,
                                   cell_style style, cell_hyperlink hyperlink = no_cell_hyperlink,
                                   cell_flags flags = cell_flags::none) noexcept;

    void copy_rect(interop::cell_rect source, interop::cell_rect clip, bool use_clip, coord destination) noexcept;
    void copy_rect_rows(std::int32_t copy_left, std::int32_t copy_top, std::int32_t copy_right,
                        std::int32_t copy_bottom, std::int32_t destination_x, std::int32_t destination_y,
                        bool descending) noexcept;
    void fill_scroll_segment(std::int32_t x, std::int32_t y, std::int32_t width, char16_t fill_char,
                             std::uint16_t fill_attr) noexcept;
    void scroll_rect(interop::cell_rect source, interop::cell_rect clip, bool use_clip, coord destination,
                     char16_t fill_char, std::uint16_t fill_attr) noexcept;

    // Full-page vertical scroll. On the main page, the top lines are moved to
    // scrollback; the alternate page never records history.
    void scroll_up(std::size_t lines, cell_style fill_style = default_cell_style);
    void scroll_region_up(interop::cell_rect area, std::size_t lines, cell_style fill_style = default_cell_style);
    void scroll_region_down(interop::cell_rect area, std::size_t lines, cell_style fill_style = default_cell_style);

    void resize(interop::cell_extent size, cell_style fill_style = default_cell_style);
    // UI-window resize path: reflow H logical lines intersecting the old
    // visible window, plus H lines needed to keep M as the last height rows.
    // M is always rebuilt. Non-UI callers use resize() for full history reflow.
    void resize_with_visible_history(interop::cell_extent size, cell_style fill_style, interop::row_window visible);
    // The one-argument form clears the alternate buffer on entry and exit.
    // The two-argument form lets 47 preserve it and 1047 clear it on exit.
    void set_alternate(bool enabled);
    void set_alternate(bool enabled, bool clear);
    [[nodiscard]] bool alternate_active() const noexcept
    {
        return alternate_active_;
    }

    [[nodiscard]] std::size_t history_size() const noexcept
    {
        return history_.size();
    }

    // F's locked history-window top. 0 means F is unlocked; a nonzero value
    // stores (top row offset from history top) + 1. The window row count is
    // not stored here; it comes from the current render window.
    [[nodiscard]] history_view_top history_lock_top() const noexcept
    {
        return history_lock_top_;
    }

    [[nodiscard]] bool history_lock_active() const noexcept
    {
        return history_lock_top_ != 0;
    }

    // Multiple screen-buffer owners may update F under the buffer lock.
    void set_history_lock_top(history_view_top value) noexcept;

    [[nodiscard]] history_layout_generation_value history_layout_generation() const noexcept
    {
        return history_layout_generation_;
    }

    [[nodiscard]] history_reflow_generation_value history_reflow_generation() const noexcept
    {
        return history_reflow_generation_;
    }

    // Per-row stale is derived from row width, not stored per row. The single
    // history-wide flag below avoids rescanning H after a full reflow.
    [[nodiscard]] bool history_row_stale(std::size_t index) const noexcept;
    [[nodiscard]] bool history_has_stale_rows() const noexcept;

    // Full history layout repair. Callers must invoke this before mapping
    // history virtual rows when a stale history row may be read.
    void ensure_history_layout();

    [[nodiscard]] std::uint64_t history_appended_total() const noexcept
    {
        return history_appended_total_;
    }

    [[nodiscard]] std::uint64_t history_trimmed_total() const noexcept
    {
        return history_trimmed_total_;
    }

    // Trimming removes front rows; it must not turn a locked viewport into M.
    // Keep F as a top-relative row index and only clamp it when the new H is
    // shorter than F (e.g. an explicit limit reduction). If H becomes empty,
    // there are no rows left that could be stale, so the cached stale flag is
    // cleared as a consequence of empty H, not because trimming fixed rows.
    void normalize_history_lock_after_trim() noexcept;

    // Renderer mirrors use this to follow source history trims without reading
    // or clearing the source damage metadata.
    void drop_history_front(std::size_t count)
    {
        assert(count <= history_.size());
        for (std::size_t i = 0; i < count; ++i)
        {
            history_.pop_front();
        }
        history_trimmed_total_ += count;
        if (count != 0)
        {
            normalize_history_lock_after_trim();
            ++history_layout_generation_;
        }
    }

    [[nodiscard]] std::size_t history_limit() const noexcept
    {
        return history_limit_;
    }

    void set_history_limit(std::size_t limit)
    {
        history_limit_ = limit;
        trim_history();
    }

    [[nodiscard]] std::span<const cell> history_line(std::size_t index) const;
    [[nodiscard]] row_block copy_history_row(std::size_t index) const;
    [[nodiscard]] history_row_revision_value history_row_revision(std::size_t index) const noexcept;
    void append_history(row_block row);
    [[nodiscard]] line_flags history_flags(std::size_t index) const noexcept;
    [[nodiscard]] std::optional<std::int32_t> history_command_exit_code(std::size_t index) const noexcept;
    void clear_history();

    // 虚拟行 = 历史行（0..history_size-1）+ 可见行（history_size..）。窗口选区
    // 可以跨历史和可见区，取文本时必须用这套坐标，而不是只看可见行。
    [[nodiscard]] std::size_t virtual_height() const noexcept
    {
        return history_.size() + height();
    }

    template <typename String>
    void virtual_line_text_into(std::size_t virtual_y, String &result) const;
    template <typename String>
    void virtual_glyph_at_into(std::size_t x, std::size_t virtual_y, String &result) const;
    [[nodiscard]] bool virtual_is_trailing(std::size_t x, std::size_t virtual_y) const;

    [[nodiscard]] style_table &styles() noexcept
    {
        return styles_;
    }

    [[nodiscard]] const style_table &styles() const noexcept
    {
        return styles_;
    }

    [[nodiscard]] hyperlink_table &hyperlinks() noexcept
    {
        return hyperlinks_;
    }

    [[nodiscard]] const hyperlink_table &hyperlinks() const noexcept
    {
        return hyperlinks_;
    }

    [[nodiscard]] image_table &images() noexcept
    {
        return images_;
    }

    [[nodiscard]] const image_table &images() const noexcept
    {
        return images_;
    }

    [[nodiscard]] const image_fragment *image_of(const cell &value) const noexcept;

    [[nodiscard]] grapheme_store &row_graphemes(std::size_t y) noexcept
    {
        return active_page().graphemes(y);
    }

    [[nodiscard]] const grapheme_store &row_graphemes(std::size_t y) const noexcept
    {
        return active_page().graphemes(y);
    }

    [[nodiscard]] grapheme_store &history_graphemes(std::size_t index) noexcept;
    [[nodiscard]] const grapheme_store &history_graphemes(std::size_t index) const noexcept;

    [[nodiscard]] std::span<const char16_t> cluster_of(std::size_t y, const cell &value) const noexcept;
    [[nodiscard]] std::span<const char16_t> history_cluster_of(std::size_t index, const cell &value) const noexcept;
    void compact_row_graphemes(std::size_t y);
    [[nodiscard]] bool row_damaged(std::size_t y) const noexcept;
    void clear_damage() noexcept;
    [[nodiscard]] bool has_damage() const noexcept
    {
        return active_page().has_damage();
    }
    [[nodiscard]] bool has_pending_scroll() const noexcept
    {
        return pending_scroll_up_ != 0;
    }
    [[nodiscard]] std::size_t take_scroll_up() noexcept
    {
        const auto value = pending_scroll_up_;
        pending_scroll_up_ = 0;
        return value;
    }

  private:
    // Both text-row branches need the same "the row is full" handling. Keeping
    // it as members instead of a capturing closure avoids the lambda object and
    // its indirect call in the hot loop.
    template <config::text_measurement Mode = config::text_measurement::console, bool AmbiguousIsWide = false>
    text_write_result write_text_row(std::u16string_view text, std::span<const std::uint8_t> widths, cell_style style,
                                     bool wrap_at_eol, cell_hyperlink hyperlink) noexcept;
    [[nodiscard]] bool wraps_to_next_row() noexcept;
    [[nodiscard]] bool line_ended(text_write_result &result, bool wrap_at_eol) noexcept;
    [[nodiscard]] bool ensure_text_room(interop::column_count columns, bool wrap_at_eol,
                                        text_write_result &result) noexcept;
    void finish_text_write(text_write_result &result) noexcept;

    [[nodiscard]] page &active_page() noexcept;
    [[nodiscard]] const page &active_page() const noexcept;
    void clear_wide_neighborhood(page &target, row_block &row, std::size_t x, bool mark_damage);
    void clear_continuation_neighborhood(page &target, row_block &row, std::size_t x, const cell &old,
                                         bool mark_damage);
    void clear_wide_head_neighborhood(page &target, row_block &row, std::size_t x, const cell &old, bool mark_damage);
    void write_cell(page &target, std::size_t x, std::size_t y, cell value, bool mark_damage);
    [[nodiscard]] static char_info char_info_from(const char_info &value) noexcept;
    [[nodiscard]] static char_info char_info_from(const interop::win32::char_info &value) noexcept;
    template <typename Value>
    std::size_t write_char_info_values(interop::cell_rect area, std::span<const Value> values) noexcept;
    template <typename Value>
    std::size_t write_char_info_row(page &target, std::int32_t y, std::int32_t x_begin, std::int32_t x_end,
                                    std::span<const Value> values, std::size_t index) noexcept;
    template <typename Value>
    std::size_t write_char_info_cell(page &target, std::int32_t y, std::int32_t x, std::int32_t x_end,
                                     std::span<const Value> values, std::size_t index, bool &wrote_row) noexcept;
    void repair_wide_pairs(std::size_t y, std::size_t first, std::size_t last);
    [[nodiscard]] cell_style style_for_legacy(std::uint16_t attributes);
    void trim_history();
    void stamp_history_row(row_block &row) noexcept;
    [[nodiscard]] const row_block &virtual_row_block(std::size_t virtual_row) const noexcept;
    [[nodiscard]] std::size_t logical_line_start(std::size_t virtual_row) const noexcept;
    [[nodiscard]] std::pair<std::size_t, std::size_t> reflow_source_cursor() const noexcept;
    [[nodiscard]] std::size_t reflow_group_end(std::size_t start, std::size_t last) const noexcept;
    [[nodiscard]] row_block make_reflow_row(std::size_t width, cell_style fill_style, line_flags flags,
                                            std::int32_t command_exit_code) const noexcept;
    [[nodiscard]] row_block make_reflow_group_row(std::size_t start, std::size_t width, cell_style fill_style,
                                                  line_flags &base_flags, std::int32_t &base_exit_code) const noexcept;
    void wrap_reflow_row(row_block &current, std::size_t target_columns, std::size_t width, cell_style fill_style,
                         line_flags base_flags, std::int32_t base_exit_code, bizwen::deque<row_block> &rows);
    void copy_reflow_cluster(row_block &current, cell &value, const row_block &source) const noexcept;
    void write_reflow_cell(row_block &current, std::size_t target_columns, std::size_t width, const cell &value,
                           std::size_t columns, bool cursor_here, bizwen::deque<row_block> &rows, bool &cursor_found,
                           std::size_t &cursor_result_row, std::size_t &cursor_result_column);
    void prepare_reflow_cell(row_block &current, std::size_t &target_columns, std::size_t width, cell_style fill_style,
                             line_flags base_flags, std::int32_t base_exit_code, cell &value, std::size_t &columns,
                             bizwen::deque<row_block> &rows);
    void append_reflow_cell(row_block &current, std::size_t &target_columns, std::size_t width, cell_style fill_style,
                            line_flags base_flags, std::int32_t base_exit_code, const row_block &source, std::size_t x,
                            bool cursor_here, bizwen::deque<row_block> &rows, bool &cursor_found,
                            std::size_t &cursor_result_row, std::size_t &cursor_result_column, bool &content_found,
                            std::size_t &content_row, std::size_t &content_column);
    void mark_reflow_source_row(std::size_t row, std::size_t marker_source_row, bizwen::deque<row_block> &rows,
                                std::size_t target_columns, bool &content_found, std::size_t &content_row,
                                std::size_t &content_column, bool &marker_found, std::size_t &marker_result_row);
    void finish_reflow_source_row(bool cursor_line, std::size_t row, std::size_t cursor_row, std::size_t target_columns,
                                  bizwen::deque<row_block> &rows, bool &cursor_found, std::size_t &cursor_result_row,
                                  std::size_t &cursor_result_column, bool &content_found, std::size_t &content_row,
                                  std::size_t &content_column);
    void append_reflow_source_row(row_block &current, std::size_t &target_columns, std::size_t width,
                                  cell_style fill_style, line_flags base_flags, std::int32_t base_exit_code,
                                  std::size_t row, bool cursor_line, std::size_t cursor_row, std::size_t cursor_column,
                                  bizwen::deque<row_block> &rows, bool &cursor_found, std::size_t &cursor_result_row,
                                  std::size_t &cursor_result_column, bool &content_found, std::size_t &content_row,
                                  std::size_t &content_column, std::size_t marker_source_row, bool &marker_found,
                                  std::size_t &marker_result_row);
    void append_reflow_group(std::size_t start, std::size_t end, std::size_t width, cell_style fill_style,
                             bool include_cursor, std::size_t cursor_row, std::size_t cursor_column,
                             bizwen::deque<row_block> &rows, bool &cursor_found, std::size_t &cursor_result_row,
                             std::size_t &cursor_result_column, bool &group_has_content, std::size_t &group_content_row,
                             std::size_t marker_source_row, bool &marker_found, std::size_t &marker_result_row);
    void append_blank_reflow_group(bizwen::deque<row_block> &rows, std::size_t group_start_rows, std::size_t width,
                                   cell_style fill_style, line_flags base_flags, std::int32_t base_exit_code);
    void trim_reflow_group(bizwen::deque<row_block> &rows, row_block &current, std::size_t content_row,
                           std::size_t content_column);
    void finish_reflow_group(bizwen::deque<row_block> &rows, std::size_t group_start_rows, std::size_t width,
                             cell_style fill_style, line_flags base_flags, std::int32_t base_exit_code,
                             row_block &current, bool content_found, std::size_t content_row,
                             std::size_t content_column, bool &group_has_content, std::size_t &group_content_row);
    void trim_reflow_range(bizwen::deque<row_block> &rows, std::size_t base_rows, bool any_content,
                           std::size_t last_content_row);
    void reflow_range_append(std::size_t first, std::size_t last, std::size_t width, cell_style fill_style,
                             bool include_cursor, std::size_t cursor_row, std::size_t cursor_column,
                             std::size_t marker_source_row, bool &marker_found, std::size_t &marker_result_row,
                             bool trim_trailing_blank, bizwen::deque<row_block> &rows, bool &cursor_found,
                             std::size_t &cursor_result_row, std::size_t &cursor_result_column);
    void reflow_range(std::size_t first, std::size_t last, std::size_t width, cell_style fill_style,
                      bool include_cursor, std::size_t cursor_row, std::size_t cursor_column,
                      std::size_t marker_source_row, bool &marker_found, std::size_t &marker_result_row,
                      bizwen::deque<row_block> &rows, bool &cursor_found, std::size_t &cursor_result_row,
                      std::size_t &cursor_result_column);
    void prepend_reflow_segment(bizwen::deque<row_block> &rows, std::size_t segment_start, bool &cursor_found,
                                std::size_t &cursor_result_row, bool &marker_found, std::size_t &marker_result_row);
    void prepend_old_history_rows(bizwen::deque<row_block> &rows, std::size_t first, std::size_t last,
                                  bool &cursor_found, std::size_t &cursor_result_row, bool &marker_found,
                                  std::size_t &marker_result_row);
    [[nodiscard]] std::size_t reflow_tail_for_visible(
        std::size_t width, std::size_t height, std::size_t old_history_rows, std::size_t old_total_rows,
        std::size_t marker_source, bool map_cursor, std::pair<std::size_t, std::size_t> cursor_source,
        cell_style fill_style, bizwen::deque<row_block> &rows, bool &cursor_found, std::size_t &cursor_row,
        std::size_t &cursor_column, bool &marker_found, std::size_t &marker_row);
    [[nodiscard]] std::size_t reflow_visible_segment(std::size_t width, std::size_t height, std::size_t visible_rows,
                                                     std::size_t v_group_start, std::size_t tail_start,
                                                     cell_style fill_style, bizwen::deque<row_block> &rows,
                                                     bool &cursor_found, std::size_t &cursor_row,
                                                     std::size_t &cursor_column);
    void prepend_visible_h_history(bizwen::deque<row_block> &rows, std::size_t v_group_start, std::size_t v_end,
                                   std::size_t tail_start, bool separate_v, std::size_t v_segment_rows,
                                   bool &cursor_found, std::size_t &cursor_row, bool &marker_found,
                                   std::size_t &marker_row);
    void set_visible_history_lock(std::size_t history_count, bool v_in_history, bool separate_v,
                                  std::size_t v_group_start, std::size_t v_end, std::size_t tail_start,
                                  bool marker_found, std::size_t marker_row, std::size_t old_width, std::size_t width);
    void update_visible_history_cursor(bool map_cursor, bool cursor_found, std::size_t cursor_row,
                                       std::size_t cursor_column, std::size_t history_count, std::size_t active_rows,
                                       std::size_t width, std::size_t height);
    void finish_visible_history_reflow(std::size_t width, std::size_t height, std::size_t visible_rows,
                                       bool v_in_history, bool separate_v, std::size_t v_group_start, std::size_t v_end,
                                       std::size_t tail_start, bool marker_found, std::size_t marker_row,
                                       bool cursor_found, std::size_t cursor_row, std::size_t cursor_column,
                                       bool map_cursor, std::size_t old_width, interop::cell_extent size,
                                       cell_style fill_style, bool reset_alternate, bizwen::deque<row_block> &rows);
    void reflow_visible_history(interop::cell_extent size, cell_style fill_style, interop::row_window visible,
                                bool reset_alternate, bool map_cursor);
    [[nodiscard]] std::size_t trim_reflow_history(bizwen::deque<row_block> &rows, std::size_t height,
                                                  bool &cursor_found, std::size_t &cursor_row) const noexcept;
    [[nodiscard]] bool row_has_reflow_content(const row_block &row) const noexcept;
    void trim_same_width_trailing_blank_rows(bizwen::deque<row_block> &rows, std::size_t minimum_rows) noexcept;
    void update_reflow_cursor(std::size_t cursor_row, std::size_t cursor_column, std::size_t history_count,
                              std::size_t width, std::size_t height, bool map_cursor) noexcept;
    void install_reflow_main(interop::cell_extent size, cell_style fill_style, bool reset_alternate,
                             bizwen::deque<row_block> &rows, std::size_t active_rows) noexcept;
    void move_existing_rows(bizwen::deque<row_block> &rows);
    void commit_reflow_history(bizwen::deque<row_block> &rows, std::size_t history_count);
    void repack_rows_same_width(interop::cell_extent size, cell_style fill_style, bool reset_alternate,
                                bool map_cursor);
    void reflow_all_rows(interop::cell_extent size, cell_style fill_style, bool reset_alternate, bool map_cursor,
                         bool preserve_lock);
    [[nodiscard]] std::size_t full_reflow_lock_marker() const noexcept;
    [[nodiscard]] static std::size_t reflow_lock_after_trim(bool marker_found, std::size_t marker_row,
                                                            std::size_t dropped, std::size_t history_count) noexcept;
    void install_full_reflow(interop::cell_extent size, cell_style fill_style, bool reset_alternate, bool map_cursor,
                             bizwen::deque<row_block> &rows, std::size_t history_count, std::size_t active_rows,
                             std::size_t cursor_result_row, std::size_t cursor_result_column, std::size_t lock_top);

    [[nodiscard]] interop::column_count history_layout_width() const noexcept;
    void resize_alternate_page(interop::cell_extent size, cell_style fill_style);
    void apply_pending_main_resize();

    interop::column_count width_{};
    interop::row_count height_{};
    coord cursor_;
    coord saved_cursor_;
    coord alternate_saved_cursor_;
    bool saved_cursor_valid_{};
    bool alternate_saved_cursor_valid_{};
    std::size_t history_limit_{};
    // Monotonic publication counters for the renderer mirror. The appended
    // counter also detects counter rollback/source replacement; the trimmed
    // counter supplies the incremental history trim delta.
    std::uint64_t history_appended_total_{};
    std::uint64_t history_trimmed_total_{};
    history_view_top history_lock_top_{};
    history_layout_generation_value history_layout_generation_{};
    history_reflow_generation_value history_reflow_generation_{};
    history_row_revision_value history_row_revision_{};
    // Fill style of the latest main/history reflow, reused by lazy history
    // repair after the original resize call has returned.
    cell_style history_reflow_fill_style_{default_cell_style};
    // May over-approximate: a partial width resize that did not cover all H
    // leaves this true even if some uncovered rows already have the new width.
    // False guarantees every history row is current. Never recomputed by
    // scanning H.
    bool history_stale_{};
    // Fill style of the latest alternate resize. Main's target size is derived
    // from width_/height_ on switch-back; this style is used only when those
    // dimensions differ from main's current size.
    cell_style pending_main_fill_style_{default_cell_style};
    std::size_t pending_scroll_up_{};
    page main_;
    viewport view_;
    // Win32 multiple screen buffers are not modeled here. This is only the VT
    // alternate screen; its storage is cleared on every leave and re-entry.
    page alternate_;
    bool alternate_active_{};
    bizwen::deque<row_block> history_;
    std::vector<cell_vector> spare_rows_;
    style_table styles_;
    cell_style default_style_id_{};
    hyperlink_table hyperlinks_;
    image_table images_;
};

inline page::page(interop::cell_extent size, cell_style fill_style) : width_{size.columns}, height_{size.rows}
{
    assert(size.columns != 0 && size.rows != 0);
    for (std::size_t y = 0; y < height_; ++y)
    {
        row_block row;
        row.reset(width_, fill_style);
        rows_.push_back(std::move(row));
    }
    mark_all_dirty();
}

inline void page::set_row_count(std::size_t count)
{
    auto size = rows_.size();
    while (size > count)
    {
        rows_.pop_back();
        --size;
    }
    while (size < count)
    {
        rows_.push_back(row_block{});
        ++size;
    }
}

inline void page::reset_rows(std::size_t first, std::size_t last, cell_style fill_style)
{
    assert(first <= last && last <= rows_.size());
    const auto begin = rows_.begin();
    const auto end = begin + static_cast<std::ptrdiff_t>(last);
    for (auto it = begin + static_cast<std::ptrdiff_t>(first); it != end; ++it)
    {
        it->reset(width_, fill_style);
    }
}

inline void page::resize_row_width(row_block &row, std::size_t old_width, std::size_t new_width, cell_style fill_style)
{
    if (new_width < old_width)
    {
        row.cells.resize(new_width);
        if (!row.cells.empty() && row.cells.back().is_wide())
        {
            row.cells.back() = cell::blank(row.cells.back().style(), row.cells.back().hyperlink());
        }
        row.state.used_columns =
            static_cast<interop::compact_column_count>(std::min<std::size_t>(row.state.used_columns, new_width));
    }
    else if (new_width > old_width)
    {
        if (fill_style == default_cell_style)
        {
            row.cells.resize(new_width);
        }
        else
        {
            row.cells.resize(new_width, cell::blank(fill_style));
        }
    }
}

inline void page::resize_rows_width(std::size_t first_row, std::size_t old_width, std::size_t new_width,
                                    cell_style fill_style)
{
    const auto begin = rows_.begin();
    const auto end = rows_.end();
    for (auto it = begin + static_cast<std::ptrdiff_t>(first_row); it != end; ++it)
    {
        resize_row_width(*it, old_width, new_width, fill_style);
    }
}

inline void page::reset(interop::cell_extent size, cell_style fill_style)
{
    width_ = size.columns;
    height_ = size.rows;
    set_row_count(height_);
    reset_rows(0, rows_.size(), fill_style);
    mark_all_dirty();
}

inline void page::install_rows(interop::cell_extent size, cell_style fill_style, bizwen::deque<row_block> &rows,
                               std::size_t active_rows)
{
    const auto target_rows = static_cast<std::size_t>(size.rows);
    assert(active_rows <= rows.size() && active_rows <= target_rows);
    width_ = size.columns;
    height_ = size.rows;
    set_row_count(target_rows);
    reset_rows(active_rows, target_rows, fill_style);
    const auto begin = rows_.begin();
    auto destination = begin + static_cast<std::ptrdiff_t>(active_rows);
    while (destination != begin)
    {
        --destination;
        auto &source = rows.back();
        assert(source.cells.size() == width_);
        *destination = std::move(source);
        rows.pop_back();
    }
    mark_all_dirty();
}

inline void page::resize_preserve_bottom(interop::cell_extent size, cell_style fill_style)
{
    const auto old_width = static_cast<std::size_t>(width_);
    const auto old_height = static_cast<std::size_t>(height_);
    const auto new_width = static_cast<std::size_t>(size.columns);
    const auto new_height = static_cast<std::size_t>(size.rows);
    assert(new_width != 0 && new_height != 0);
    const auto row_shift = static_cast<std::ptrdiff_t>(new_height) - static_cast<std::ptrdiff_t>(old_height);
    if (row_shift > 0)
    {
        for (std::ptrdiff_t i = 0; i < row_shift; ++i)
        {
            row_block row;
            row.reset(new_width, fill_style);
            rows_.push_front(std::move(row));
        }
    }
    else if (row_shift < 0)
    {
        for (std::ptrdiff_t i = 0; i < -row_shift; ++i)
        {
            rows_.pop_front();
        }
    }
    width_ = size.columns;
    height_ = size.rows;
    assert(rows_.size() == new_height);
    const auto blank_rows = row_shift > 0 ? static_cast<std::size_t>(row_shift) : 0;
    resize_rows_width(blank_rows, old_width, new_width, fill_style);
    mark_all_dirty();
}

inline void page::mark_dirty(std::size_t y) noexcept
{
    assert(y < rows_.size());
    mark_dirty(rows_[y]);
}

inline void page::mark_dirty(row_block &row) noexcept
{
    row.revision = ++revision_;
    if (full_damage_)
    {
        return;
    }
    row.state.flags |= line_flag_ops::raw(line_flag::dirty);
    damage_active_ = true;
}

inline void page::mark_used(std::size_t y, std::size_t end) noexcept
{
    assert(y < rows_.size());
    mark_used(rows_[y], end);
}

inline void page::mark_used(row_block &row, std::size_t end) noexcept
{
    assert(end <= width_);
    assert(end <= std::numeric_limits<std::uint16_t>::max());
    row.state.used_columns = std::max<std::uint16_t>(row.state.used_columns, static_cast<std::uint16_t>(end));
}

inline void page::clear_damage() noexcept
{
    for (auto &row : rows_)
    {
        row.state.flags = line_flag_ops::without(row.state.flags, line_flag::dirty);
    }
    damage_active_ = false;
    full_damage_ = false;
}

inline void page::mark_all_dirty() noexcept
{
    for (auto &row : rows_)
    {
        row.revision = ++revision_;
    }
    damage_active_ = true;
    full_damage_ = true;
}

inline screen_buffer::screen_buffer(interop::cell_extent size, std::size_t history_limit)
    : width_{size.columns}, height_{size.rows}, history_limit_{history_limit}, main_(size), view_(size),
      alternate_(size)
{
    assert(size.columns != 0 && size.rows != 0);
    default_style_id_ = styles_.intern(text_style{.legacy_attributes = 0x0007});
}

inline const cell &screen_buffer::at(std::size_t x, std::size_t y) const noexcept
{
    return active_page().at(x, y);
}

inline const row_block &screen_buffer::block(std::size_t y) const noexcept
{
    return active_page().block(y);
}

inline row_block &screen_buffer::block(std::size_t y) noexcept
{
    return active_page().block(y);
}

inline std::optional<cell> screen_buffer::try_at(coord position) const noexcept
{
    if (position.x < 0 || position.y < 0 || static_cast<std::size_t>(position.x) >= width_ ||
        static_cast<std::size_t>(position.y) >= height_)
    {
        return std::nullopt;
    }
    return at(static_cast<std::size_t>(position.x), static_cast<std::size_t>(position.y));
}

inline char_info screen_buffer::char_info_at(coord position) const noexcept
{
    const auto value = try_at(position);
    if (!value)
    {
        return char_info{};
    }
    return project_cell(*value, styles_);
}

inline std::span<cell> screen_buffer::row_cells(std::size_t y) noexcept
{
    return active_page().row_cells(y);
}

inline std::span<const cell> screen_buffer::row_cells(std::size_t y) const noexcept
{
    return active_page().row_cells(y);
}

inline row_state &screen_buffer::row(std::size_t y) noexcept
{
    return active_page().row(y);
}

inline const row_state &screen_buffer::row(std::size_t y) const noexcept
{
    return active_page().row(y);
}

inline line_flags screen_buffer::flags(std::size_t y) const noexcept
{
    return active_page().row(y).flags;
}

inline void screen_buffer::set_flags(std::size_t y, line_flags value) noexcept
{
    active_page().row(y).flags = value;
    active_page().mark_dirty(y);
}

inline void screen_buffer::add_flags(std::size_t y, line_flag value) noexcept
{
    auto &target = active_page();
    auto &row = target.row(y);
    row.flags = line_flag_ops::combine(row.flags, line_flag_ops::raw(value));
    target.mark_dirty(y);
}

inline bool screen_buffer::wraps_to_next_row() noexcept
{
    assert(cursor_.y >= 0 && static_cast<std::size_t>(cursor_.y) < height_);
    cursor_.x = 0;
    add_flags(static_cast<std::size_t>(cursor_.y), line_flag::wrap);
    ++cursor_.y;
    return static_cast<std::size_t>(cursor_.y) < height_;
}

inline bool screen_buffer::line_ended(text_write_result &result, bool wrap_at_eol) noexcept
{
    result.row_end = true;
    return wrap_at_eol && wraps_to_next_row();
}

inline bool screen_buffer::ensure_text_room(interop::column_count columns, bool wrap_at_eol,
                                            text_write_result &result) noexcept
{
    if (cursor_.x + columns <= width_)
    {
        return true;
    }
    if (!line_ended(result, wrap_at_eol))
    {
        return false;
    }
    add_flags(static_cast<std::size_t>(cursor_.y), line_flag::wrapped);
    return true;
}

inline void screen_buffer::finish_text_write(text_write_result &result) noexcept
{
    if (cursor_.x >= width_)
    {
        cursor_.x = width_ - 1;
        result.row_end = true;
    }
    if (cursor_.y >= height_)
    {
        cursor_.y = height_ - 1;
        result.row_end = true;
        result.needs_scroll = true;
    }
}

inline void screen_buffer::remove_flags(std::size_t y, line_flag value) noexcept
{
    auto &target = active_page().row(y);
    target.flags = line_flag_ops::without(target.flags, value);
}

inline bool screen_buffer::has_flag(std::size_t y, line_flag value) const noexcept
{
    return line_flag_ops::has(active_page().row(y).flags, value);
}

inline bool screen_buffer::is_double_width(std::size_t y) const noexcept
{
    return has_flag(y, line_flag::double_width);
}

inline bool screen_buffer::is_double_height_top(std::size_t y) const noexcept
{
    return has_flag(y, line_flag::double_height_top);
}

inline bool screen_buffer::is_double_height_bottom(std::size_t y) const noexcept
{
    return has_flag(y, line_flag::double_height_bottom);
}

inline void screen_buffer::set_command_exit_code(std::size_t y, std::int32_t code) noexcept
{
    active_page().row(y).command_exit_code = code;
}

inline void screen_buffer::clear_command_exit_code(std::size_t y) noexcept
{
    active_page().row(y).command_exit_code = no_command_exit_code;
}

inline std::optional<std::int32_t> screen_buffer::command_exit_code(std::size_t y) const noexcept
{
    const auto code = active_page().row(y).command_exit_code;
    return code == no_command_exit_code ? std::nullopt : std::optional<std::int32_t>{code};
}

[[nodiscard]] inline std::uint32_t legacy_ansi_index(std::uint16_t bgri) noexcept
{
    return static_cast<std::uint32_t>((bgri & 0x04 ? 1u : 0u) | (bgri & 0x02 ? 2u : 0u) | (bgri & 0x01 ? 4u : 0u) |
                                      (bgri & 0x08 ? 8u : 0u));
}

inline cell_style screen_buffer::style_for_legacy(std::uint16_t attributes)
{
    if (attributes == 0x0007)
    {
        return default_style_id_;
    }

    auto value = text_style{};
    value.legacy_attributes = attributes;
    if ((attributes & 0x0008) != 0)
    {
        value.attributes |= text_style_attribute_bit(text_style_attribute::bold);
    }
    if ((attributes & 0x8000) != 0)
    {
        value.attributes |= text_style_attribute_bit(text_style_attribute::underline);
    }
    if ((attributes & 0x4000) != 0)
    {
        value.attributes |= text_style_attribute_bit(text_style_attribute::negative);
    }
    value.foreground = color{color_kind::indexed, legacy_ansi_index(attributes & 0x0F)};
    value.background = ((attributes >> 4) & 0x0F) == 0
                           ? color{}
                           : color{color_kind::indexed, legacy_ansi_index((attributes >> 4) & 0x0F)};
    return styles_.intern(value);
}

inline void screen_buffer::clear_continuation_neighborhood(page &target, row_block &row, std::size_t x, const cell &old,
                                                           bool mark_damage)
{
    if (x == 0)
    {
        // A tail without a head is malformed input, not a valid pair.
        row.cells[x] = cell::blank(old.style(), old.hyperlink());
        if (mark_damage)
            target.mark_dirty(row);
        return;
    }
    assert(row.cells[x - 1].is_wide());
    const auto &head = row.cells[x - 1];
    row.cells[x - 1] = cell::blank(head.style(), head.hyperlink());
    if (mark_damage)
        target.mark_dirty(row);
}

inline void screen_buffer::clear_wide_head_neighborhood(page &target, row_block &row, std::size_t x, const cell &old,
                                                        bool mark_damage)
{
    if (x + 1 >= width_)
    {
        // A wide head at the last column is malformed; clear it rather than
        // writing past the row.
        row.cells[x] = cell::blank(old.style(), old.hyperlink());
        if (mark_damage)
            target.mark_dirty(row);
        return;
    }
    assert(row.cells[x + 1].is_continuation());
    auto &tail = row.cells[x + 1];
    tail = cell::blank(old.style(), old.hyperlink());
    if (mark_damage)
        target.mark_dirty(row);
}

inline void screen_buffer::clear_wide_neighborhood(page &target, row_block &row, std::size_t x, bool mark_damage)
{
    assert(x < width_);
    const auto old = row.cells[x];
    if (old.is_continuation())
    {
        clear_continuation_neighborhood(target, row, x, old, mark_damage);
        return;
    }
    if (old.is_wide())
    {
        clear_wide_head_neighborhood(target, row, x, old, mark_damage);
    }
}

inline void screen_buffer::write_cell(std::size_t x, std::size_t y, cell value, bool mark_damage)
{
    write_cell(active_page(), x, y, value, mark_damage);
}

inline void screen_buffer::write_cell(page &target, std::size_t x, std::size_t y, cell value, bool mark_damage)
{
    assert(x < width_);
    assert(y < height_);
    const bool wide = value.is_wide();
    assert(!wide || x + 1 < width_);

    auto &row = target.block(y);
    // Re-writing an existing pair's tail must not clear its head first.
    if (!(value.is_continuation() && row.cells[x].is_continuation()))
    {
        clear_wide_neighborhood(target, row, x, mark_damage);
    }
    if (wide)
    {
        clear_wide_neighborhood(target, row, x + 1, mark_damage);
    }

    // A single write reports damage and used columns once for the whole
    // cluster; the helpers below tolerate the wide tail sharing the row.
    row.cells[x] = value;
    if (wide)
    {
        row.cells[x + 1] = cell::tail(value.style(), value.hyperlink(), value.flags());
    }
    if (mark_damage)
        target.mark_dirty(row);
    target.mark_used(row, x + (wide ? 2 : 1));
}

inline void screen_buffer::repair_wide_pairs(std::size_t y, std::size_t first, std::size_t last)
{
    assert(y < height_);
    assert(first <= last && last <= width_);
    auto &target = active_page();
    auto row = target.row_cells(y);
    for (std::size_t x = first; x < last; ++x)
    {
        if (row[x].is_continuation())
        {
            if (x == 0 || !row[x - 1].is_wide())
            {
                row[x] = cell::blank(row[x].style(), row[x].hyperlink());
            }
            continue;
        }
        if (!row[x].is_wide())
        {
            continue;
        }
        if (x + 1 >= width_ || !row[x + 1].is_continuation())
        {
            row[x] = cell::blank(row[x].style(), row[x].hyperlink());
            continue;
        }
        ++x;
    }
}

inline bool screen_buffer::write_scalar(std::size_t x, std::size_t y, char16_t primary, cell_style style,
                                        cell_width width, cell_hyperlink hyperlink, cell_flags flags)
{
    if (x >= width_ || y >= height_ || (width == cell_width::wide && x + 1 >= width_))
    {
        return false;
    }
    if (width == cell_width::tail)
    {
        write_cell(x, y, cell::tail(style, hyperlink, flags));
        return true;
    }
    if (width == cell_width::wide && flags == cell_flags::none)
    {
        return write_wide_scalar(x, y, primary, style, hyperlink);
    }

    write_cell(x, y, cell::scalar(primary, style, width, hyperlink, flags));
    return true;
}

inline bool screen_buffer::write_wide_scalar(std::size_t x, std::size_t y, char16_t primary, cell_style style,
                                             cell_hyperlink hyperlink, cell_flags flags)
{
    assert(x + 1 < width_);
    auto &target = active_page();
    auto cells = target.row_cells(y);

    // 只清理会被覆盖成孤儿的另一半；不必像通用 write_cell 那样做两次
    // clear_wide_neighborhood（它还会重复检查即将被覆盖的单元）。
    if (x > 0 && cells[x].is_continuation())
    {
        cells[x - 1] = cell::blank(cells[x - 1].style(), cells[x - 1].hyperlink());
    }
    if (x + 2 < width_ && cells[x + 2].is_continuation())
    {
        cells[x + 2] = cell::blank(cells[x + 2].style(), cells[x + 2].hyperlink());
    }

    cells[x] = cell::scalar(primary, style, cell_width::wide, hyperlink, flags);
    cells[x + 1] = cell::tail(style, hyperlink, flags);
    target.mark_dirty(y);
    target.mark_used(y, x + 2);
    return true;
}

inline std::size_t screen_buffer::write_ascii(std::size_t x, std::size_t y, std::u16string_view text, cell_style style,
                                              cell_hyperlink hyperlink, cell_flags flags)
{
    if (x >= width_ || y >= height_ || text.empty())
    {
        return 0;
    }

    const auto count = std::min(text.size(), width_ - x);
    write_ascii_run(x, y, text.substr(0, count), style, hyperlink, flags);
    return count;
}

inline void screen_buffer::write_ascii_run(std::size_t x, std::size_t y, std::u16string_view text, cell_style style,
                                           cell_hyperlink hyperlink, cell_flags flags)
{
    assert(!text.empty());
    assert(x < width_);
    assert(y < height_);
    assert(x + text.size() <= width_);

    const auto count = text.size();
    auto &target = active_page();
    auto cells = target.row_cells(y);
    // 整段 ASCII 只有字符不同；复制同一原型并改写 primary，避免逐 cell 重新
    // 计算 type/width/flags/style/hyperlink 这些恒定 bitfield。窄 cell 是绝对
    // 主体，因此把宽度检查留在同一个循环里，不再先扫一遍再写一遍。
    const auto prototype = cell::scalar(u' ', style, cell_width::narrow, hyperlink, flags);
    if (target.row(y).used_columns == 0)
    {
        // 尚未使用过的行（新滚出的空行）没有任何宽字符配对需要检查，
        // 直接写整段，省掉逐 cell 的 width 分支。
        for (std::size_t index = 0; index < count; ++index)
        {
            auto value = prototype;
            value.primary_ = text[index];
            cells[x + index] = value;
        }
        target.mark_dirty(y);
        target.mark_used(y, x + count);
        return;
    }

    for (std::size_t index = 0; index < count; ++index)
    {
        if (cells[x + index].width() != cell_width::narrow)
        {
            write_cell(target, x + index, y, cell::scalar(text[index], style, cell_width::narrow, hyperlink, flags),
                       false);
            continue;
        }
        auto value = prototype;
        value.primary_ = text[index];
        cells[x + index] = value;
    }
    target.mark_dirty(y);
    target.mark_used(y, x + count);
}

inline void screen_buffer::insert_text_columns(std::size_t x, std::size_t y, std::size_t count,
                                               std::size_t right) noexcept
{
    assert(y < height_);
    assert(x <= right && right <= width_);
    if (count == 0 || x >= right)
    {
        return;
    }

    auto &target = active_page();
    const auto used = static_cast<std::size_t>(target.row(y).used_columns);
    const auto remaining = right - x;
    const auto shift = std::min(count, remaining);
    const auto copy_width = remaining - shift;
    if (copy_width != 0)
    {
        copy_rect(interop::make_cell_rect(x, y, copy_width, 1), interop::cell_rect{}, false,
                  coord{static_cast<std::int32_t>(x + shift), static_cast<std::int32_t>(y)});
    }
    target.mark_used(y, std::min(used + shift, right));
}

inline screen_buffer::text_write_result screen_buffer::write_text_row_ascii(std::u16string_view text, cell_style style,
                                                                            bool wrap_at_eol, cell_hyperlink hyperlink,
                                                                            cell_flags flags, bool insert_mode) noexcept
{
    assert(!text.empty());
    assert(cursor_.x >= 0 && static_cast<std::size_t>(cursor_.x) < width_);
    assert(cursor_.y >= 0 && static_cast<std::size_t>(cursor_.y) < height_);
    text_write_result result;

    // Mirrors write_text_row's grapheme branch with two simplifications the
    // parser's guarantee allows: every unit is already one cell wide, so there
    // is no cluster scan, no explicit width table and no width clamp.
    for (;;)
    {
        const auto room = static_cast<std::size_t>(width_) - static_cast<std::size_t>(cursor_.x);
        const auto remaining = text.size() - result.consumed;
        const auto run = remaining < room ? remaining : room;
        if (insert_mode)
        {
            insert_text_columns(static_cast<std::size_t>(cursor_.x), static_cast<std::size_t>(cursor_.y), run, width_);
        }
        write_ascii_run(static_cast<std::size_t>(cursor_.x), static_cast<std::size_t>(cursor_.y),
                        text.substr(result.consumed, run), style, hyperlink, flags);
        cursor_.x += static_cast<std::int32_t>(run);
        result.consumed += run;

        if (result.consumed == text.size())
        {
            break;
        }

        assert(static_cast<std::size_t>(cursor_.x) == width_);

        // The row is full and text remains: wrap exactly like write_text_row.
        if (!line_ended(result, wrap_at_eol))
        {
            break;
        }
        add_flags(static_cast<std::size_t>(cursor_.y), line_flag::wrapped);
    }

    finish_text_write(result);
    return result;
}

inline bool screen_buffer::write_cluster(std::size_t x, std::size_t y, std::span<const char16_t> cluster,
                                         cell_style style, cell_width width, cell_hyperlink hyperlink, cell_flags flags)
{
    if (x >= width_ || y >= height_ || cluster.empty())
    {
        return false;
    }

    // 超过 store 单 cluster 上限的内容无法保存，按 U+FFFD 标量写入。
    if (cluster.size() > grapheme_store::max_cluster_length)
    {
        return write_scalar(x, y, u'\uFFFD', style, width, hyperlink, flags);
    }

    if (width == cell_width::wide && x + 1 >= width_)
    {
        return false;
    }

    // 行 store 容量不足时先原地整理：编辑会留下不可达的旧片段，整理后
    // 单行必然装得下（width_ * max_cluster_length 远小于 store 的 16M 单元）。
    auto &store = active_page().graphemes(y);
    if (!store.can_append(cluster.size()))
    {
        compact_row_graphemes(y);
        // 单行 cluster 总量上限 width_ * max_cluster_length，远小于 store 容量，
        // 因此整理后必然可写。
        assert(store.can_append(cluster.size()));
    }

    const auto ref = active_page().graphemes(y).append(cluster);
    write_cell(x, y, cell::complex(ref.offset, ref.length, style, width, hyperlink, flags));
    return true;
}

inline bool screen_buffer::write_codepoint(std::size_t x, std::size_t y, char32_t codepoint, cell_style style,
                                           cell_width width, cell_hyperlink hyperlink, cell_flags flags)
{
    // 超出 Unicode 上界的码点需要在这里改写。
    if (codepoint > 0x10FFFFu)
    {
        codepoint = U'\xFFFD';
    }

    if (codepoint <= 0xFFFFu)
    {
        return write_scalar(x, y, static_cast<char16_t>(codepoint), style, width, hyperlink, flags);
    }

    // 扩展平面码点只有一对代理项，直接拆开写入 cluster。
    const char16_t cluster[2]{
        static_cast<char16_t>(0xD7C0u + (codepoint >> 10)),
        static_cast<char16_t>(0xDC00u + (codepoint & 0x3FFu)),
    };
    return write_cluster(x, y, std::span<const char16_t>{cluster, 2}, style, width, hyperlink, flags);
}

template <typename String>
inline void screen_buffer::glyph_at_into(std::size_t x, std::size_t y, String &result) const
{
    result.clear();
    while (x > 0 && at(x, y).is_continuation())
        --x;

    const auto &value = at(x, y);
    if (value.has_cluster())
    {
        const auto cluster = cluster_of(y, value);
        result.append(cluster.begin(), cluster.end());
    }
    else
    {
        result.push_back(value.text_unit());
    }
}

inline char32_t screen_buffer::codepoint_at(std::size_t x, std::size_t y) const
{
    while (x > 0 && at(x, y).is_continuation())
        --x;

    const auto &value = at(x, y);
    if (value.has_cluster())
    {
        const auto cluster = cluster_of(y, value);
        return next_codepoint(std::u16string_view{cluster.data(), cluster.size()}, 0).value;
    }
    return value.text_unit();
}

inline int screen_buffer::glyph_width(std::size_t x, std::size_t y) const
{
    const auto &value = at(x, y);
    if (value.is_continuation())
    {
        return 0;
    }
    return value.is_wide() ? 2 : 1;
}

inline bool screen_buffer::is_trailing(std::size_t x, std::size_t y) const
{
    return at(x, y).is_continuation();
}

inline std::size_t screen_buffer::used_columns(std::size_t y) const
{
    return active_page().row(y).used_columns;
}

template <typename String>
inline void screen_buffer::line_text_into(std::size_t y, String &result) const
{
    result.clear();
    result.reserve(width_);
    const auto &target = active_page();
    const auto row = target.row_cells(y);
    for (const auto &value : row)
    {
        if (value.is_continuation())
        {
            continue;
        }
        if (value.has_cluster())
        {
            const auto cluster = cluster_of(y, value);
            result.append(cluster.begin(), cluster.end());
        }
        else
        {
            result.push_back(value.text_unit());
        }
    }
}

template <typename String>
inline void screen_buffer::virtual_line_text_into(std::size_t virtual_y, String &result) const
{
    if (virtual_y >= history_.size())
    {
        line_text_into(virtual_y - history_.size(), result);
        return;
    }

    result.clear();
    result.reserve(width_);
    const auto line = history_line(virtual_y);
    for (std::size_t x = 0; x < line.size(); ++x)
    {
        const auto &value = line[x];
        if (value.is_continuation())
        {
            continue;
        }
        if (value.has_cluster())
        {
            const auto cluster = history_cluster_of(virtual_y, value);
            result.append(cluster.begin(), cluster.end());
        }
        else
        {
            result.push_back(value.text_unit());
        }
    }
}

template <typename String>
inline void screen_buffer::virtual_glyph_at_into(std::size_t x, std::size_t virtual_y, String &result) const
{
    if (virtual_y >= history_.size())
    {
        glyph_at_into(x, virtual_y - history_.size(), result);
        return;
    }

    result.clear();
    const auto line = history_line(virtual_y);
    while (x > 0 && line[x].is_continuation())
    {
        --x;
    }
    const auto &value = line[x];
    if (value.has_cluster())
    {
        const auto cluster = history_cluster_of(virtual_y, value);
        result.append(cluster.begin(), cluster.end());
    }
    else
    {
        result.push_back(value.text_unit());
    }
}

inline bool screen_buffer::virtual_is_trailing(std::size_t x, std::size_t virtual_y) const
{
    if (virtual_y >= history_.size())
    {
        return is_trailing(x, virtual_y - history_.size());
    }
    const auto line = history_line(virtual_y);
    return x < line.size() && line[x].is_continuation();
}

inline legacy_cell screen_buffer::legacy_at(std::size_t x, std::size_t y) const
{
    const auto value = project_cell(at(x, y), styles_);
    return legacy_cell{value.character, value.attributes};
}

inline bool screen_buffer::write_legacy_scalar(std::size_t x, std::size_t y, char16_t primary, std::uint16_t attributes,
                                               cell_width width)
{
    return write_scalar(x, y, primary, style_for_legacy(attributes), width);
}

inline bool screen_buffer::write_image(std::size_t x, std::size_t y, std::uint32_t fragment, cell_style style,
                                       cell_width width, cell_hyperlink hyperlink, cell_flags flags)
{
    assert(fragment <= 0xFFFFFFu);
    if (fragment == 0 || fragment >= images_.size())
    {
        return false;
    }

    write_cell(x, y, cell::image(fragment, style, width, hyperlink, flags));
    return true;
}

inline const image_fragment *screen_buffer::image_of(const cell &value) const noexcept
{
    if (!value.has_image())
    {
        return nullptr;
    }

    const auto id = value.image_fragment_id();
    if (id == 0 || id >= images_.size())
    {
        return nullptr;
    }
    return &images_.at(id);
}

inline void screen_buffer::fill_rect(interop::cell_rect area, cell value)
{
    const auto x_begin = static_cast<std::size_t>(area.x);
    const auto y_begin = static_cast<std::size_t>(area.y);
    const auto x_end = std::min<std::size_t>(width_, x_begin + area.width);
    const auto y_end = std::min<std::size_t>(height_, y_begin + area.height);
    if (x_begin >= x_end || y_begin >= y_end)
    {
        return;
    }

    auto &target = active_page();
    const auto repair_begin = x_begin > 0 ? x_begin - 1 : 0;
    const auto repair_end = std::min<std::size_t>(width_, x_end + 1);
    for (auto y = y_begin; y < y_end; ++y)
    {
        auto cells = target.row_cells(y);
        std::fill(cells.begin() + static_cast<std::ptrdiff_t>(x_begin),
                  cells.begin() + static_cast<std::ptrdiff_t>(x_end), value);
        if (x_begin != 0 || x_end != width_ || value.is_wide() || value.is_continuation())
        {
            repair_wide_pairs(y, repair_begin, repair_end);
        }
        target.mark_dirty(y);
        target.mark_used(y, x_end);
    }
}

inline void screen_buffer::fill_rect_unprotected(interop::cell_rect area, cell value)
{
    const auto x_begin = static_cast<std::size_t>(area.x);
    const auto y_begin = static_cast<std::size_t>(area.y);
    const auto x_end = std::min<std::size_t>(width_, x_begin + area.width);
    const auto y_end = std::min<std::size_t>(height_, y_begin + area.height);
    if (x_begin >= x_end || y_begin >= y_end)
    {
        return;
    }

    auto &target = active_page();
    for (auto y = y_begin; y < y_end; ++y)
    {
        bool wrote_row{};
        for (auto x = x_begin; x < x_end; ++x)
        {
            if (cell_flags_ops::is_protected(target.at(x, y).flags()))
            {
                continue;
            }
            write_cell(target, x, y, value, false);
            wrote_row = true;
        }
        if (wrote_row)
        {
            target.mark_dirty(y);
        }
    }
}

inline void screen_buffer::clear(cell_style style)
{
    active_page().clear(style);
}

inline void screen_buffer::clear_screen(cell_style style, bool keep_cursor_row) noexcept
{
    const auto old_cursor = cursor_;
    auto &target = active_page();
    if (keep_cursor_row)
    {
        row_block retained = std::move(target.block(static_cast<std::size_t>(old_cursor.y)));
        target.clear(style);
        target.block(0) = std::move(retained);
        target.mark_dirty(0);
        cursor_ = coord{old_cursor.x, 0};
        return;
    }
    target.clear(style);
    cursor_ = coord{0, 0};
}

inline std::size_t screen_buffer::read_char_info(interop::cell_rect area, std::span<char_info> out) const noexcept
{
    const auto x_begin = static_cast<std::size_t>(area.x);
    const auto y_begin = static_cast<std::size_t>(area.y);
    const auto x_end = std::min<std::size_t>(width_, x_begin + area.width);
    const auto y_end = std::min<std::size_t>(height_, y_begin + area.height);
    if (x_begin >= x_end || y_begin >= y_end)
    {
        return 0;
    }

    const auto &target = active_page();
    const auto out_size = out.size();
    std::size_t count = 0;
    for (auto y = y_begin; y < y_end && count < out_size; ++y)
    {
        const auto row = target.row_cells(y);
        for (auto x = x_begin; x < x_end && count < out_size; ++x)
        {
            out[count++] = project_cell(row[x], styles_);
        }
    }
    return count;
}

inline char_info screen_buffer::char_info_from(const char_info &value) noexcept
{
    return value;
}

inline char_info screen_buffer::char_info_from(const interop::win32::char_info &value) noexcept
{
    return from_win32(value);
}

template <typename Value>
inline std::size_t screen_buffer::write_char_info_cell(page &target, std::int32_t y, std::int32_t x, std::int32_t x_end,
                                                       std::span<const Value> values, std::size_t index,
                                                       bool &wrote_row) noexcept
{
    auto value = char_info_from(values[index++]);
    const auto is_tail = (value.attributes & interop::win32::lvb_trailing_byte) != 0,
               is_head = (value.attributes & interop::win32::lvb_leading_byte) != 0;
    value.attributes = static_cast<std::uint16_t>(
        value.attributes & ~(interop::win32::lvb_leading_byte | interop::win32::lvb_trailing_byte));
    const auto style = style_for_legacy(value.attributes);
    if (is_tail)
    {
        write_cell(target, static_cast<std::size_t>(x), static_cast<std::size_t>(y), cell::tail(style), false);
        wrote_row = true;
        return index;
    }
    const auto next_is_tail =
        x + 1 < x_end && index < values.size() && (values[index].attributes & interop::win32::lvb_trailing_byte) != 0;
    const auto wide = (is_head || next_is_tail) && static_cast<std::size_t>(x) + 1 < width_;
    write_cell(target, static_cast<std::size_t>(x), static_cast<std::size_t>(y),
               cell::scalar(value.character, style, wide ? cell_width::wide : cell_width::narrow), false);
    wrote_row = true;
    if (wide)
    {
        if (next_is_tail)
            ++index;
        ++x;
    }
    return index;
}

template <typename Value>
inline std::size_t screen_buffer::write_char_info_row(page &target, std::int32_t y, std::int32_t x_begin,
                                                      std::int32_t x_end, std::span<const Value> values,
                                                      std::size_t index) noexcept
{
    bool wrote_row{};
    for (auto x = x_begin; x < x_end && index < values.size(); ++x)
    {
        if (static_cast<std::size_t>(x) >= width_ || static_cast<std::size_t>(y) >= height_)
        {
            ++index;
            continue;
        }
        index = write_char_info_cell(target, y, x, x_end, values, index, wrote_row);
    }
    if (wrote_row)
    {
        target.mark_dirty(static_cast<std::size_t>(y));
    }
    return index;
}

template <typename Value>
inline std::size_t screen_buffer::write_char_info_values(interop::cell_rect area,
                                                         std::span<const Value> values) noexcept
{
    const auto x_end = static_cast<std::int32_t>(area.x) + area.width;
    const auto y_end = static_cast<std::int32_t>(area.y) + area.height;
    auto &target = active_page();
    std::size_t index = 0;
    for (auto y = static_cast<std::int32_t>(area.y); y < y_end && index < values.size(); ++y)
    {
        index = write_char_info_row(target, y, static_cast<std::int32_t>(area.x), x_end, values, index);
    }
    return index;
}

inline std::size_t screen_buffer::write_char_info(interop::cell_rect area, std::span<const char_info> values) noexcept
{
    return write_char_info_values(area, values);
}

inline std::size_t screen_buffer::read_char_info_abi(interop::cell_rect area,
                                                     std::span<interop::win32::char_info> out) const noexcept
{
    const auto x_begin = static_cast<std::size_t>(area.x);
    const auto y_begin = static_cast<std::size_t>(area.y);
    const auto x_end = std::min<std::size_t>(width_, x_begin + area.width);
    const auto y_end = std::min<std::size_t>(height_, y_begin + area.height);
    if (x_begin >= x_end || y_begin >= y_end)
    {
        return 0;
    }

    const auto &target = active_page();
    const auto out_size = out.size();
    std::size_t count = 0;
    for (auto y = y_begin; y < y_end && count < out_size; ++y)
    {
        const auto row = target.row_cells(y);
        for (auto x = x_begin; x < x_end && count < out_size; ++x)
        {
            out[count++] = to_win32(project_cell(row[x], styles_));
        }
    }
    return count;
}

inline std::size_t screen_buffer::write_char_info_abi(interop::cell_rect area,
                                                      std::span<const interop::win32::char_info> values) noexcept
{
    return write_char_info_values(area, values);
}

inline std::size_t screen_buffer::read_chars(coord start, std::span<char16_t> out) const noexcept
{
    if (start.x < 0 || start.y < 0 || static_cast<std::size_t>(start.x) >= width_ ||
        static_cast<std::size_t>(start.y) >= height_)
    {
        return 0;
    }

    const auto &target = active_page();
    const auto out_size = out.size();
    const auto start_x = static_cast<std::size_t>(start.x);
    const auto start_y = static_cast<std::size_t>(start.y);
    std::size_t count = 0;
    for (auto y = start_y; y < height_ && count < out_size; ++y)
    {
        const auto row = target.row_cells(y);
        for (auto x = y == start_y ? start_x : std::size_t{0}; x < width_ && count < out_size; ++x)
        {
            // 续接单元与图片单元没有可显示字符；其余 cell（含 cluster，
            // 其 primary 为 U+FFFD）取显示文本单元。空白 cell 的存储 primary 为 0。
            out[count++] = row[x].is_continuation() || row[x].has_image() ? u' ' : row[x].text_unit();
        }
    }
    return count;
}
inline std::size_t screen_buffer::read_attrs(coord start, std::span<std::uint16_t> out) const noexcept
{
    if (start.x < 0 || start.y < 0 || static_cast<std::size_t>(start.x) >= width_ ||
        static_cast<std::size_t>(start.y) >= height_)
    {
        return 0;
    }

    const auto &target = active_page();
    const auto out_size = out.size();
    auto x = static_cast<std::size_t>(start.x);
    auto y = static_cast<std::size_t>(start.y);
    std::size_t count = 0;
    while (count < out_size && y < height_)
    {
        const auto row = target.row_cells(y);
        for (; x < width_ && count < out_size; ++x)
        {
            out[count++] = project_cell(row[x], styles_).attributes;
        }
        x = 0;
        ++y;
    }
    return count;
}

inline std::size_t screen_buffer::write_chars(coord start, std::u16string_view text) noexcept
{
    auto x = start.x;
    auto y = start.y;
    if (x < 0 || y < 0 || static_cast<std::size_t>(x) >= width_ || static_cast<std::size_t>(y) >= height_)
    {
        return 0;
    }

    const auto text_size = text.size();
    std::size_t count = 0;
    while (count < text_size && static_cast<std::size_t>(y) < height_)
    {
        const auto decoded = next_codepoint(text, count);
        auto columns = console_width(decoded.value);
        if (columns <= 0)
        {
            columns = 1;
        }
        if (x + columns > width_)
        {
            break;
        }

        const auto &old = at(static_cast<std::size_t>(x), static_cast<std::size_t>(y));
        if (!write_codepoint(static_cast<std::size_t>(x), static_cast<std::size_t>(y), decoded.value, old.style(),
                             columns >= 2 ? cell_width::wide : cell_width::narrow, old.hyperlink(), old.flags()))
        {
            break;
        }
        count += decoded.units;
        x += columns;
        if (x >= width_)
        {
            x = 0;
            ++y;
        }
    }
    return count;
}

inline std::size_t screen_buffer::write_attrs(coord start, std::span<const std::uint16_t> attrs) noexcept
{
    auto x = start.x;
    auto y = start.y;
    if (x < 0 || y < 0 || static_cast<std::size_t>(x) >= width_ || static_cast<std::size_t>(y) >= height_)
    {
        return 0;
    }

    std::size_t count = 0;
    for (const auto attributes : attrs)
    {
        if (static_cast<std::size_t>(y) >= height_)
        {
            break;
        }
        set_attr(coord{x, y}, attributes);
        ++count;
        if (++x >= width_)
        {
            x = 0;
            ++y;
        }
    }
    return count;
}

inline void screen_buffer::fill_chars(interop::cell_rect area, char16_t character) noexcept
{
    const auto x_begin = static_cast<std::size_t>(area.x);
    const auto y_begin = static_cast<std::size_t>(area.y);
    const auto x_end = std::min<std::size_t>(width_, x_begin + area.width);
    const auto y_end = std::min<std::size_t>(height_, y_begin + area.height);
    if (x_begin >= x_end || y_begin >= y_end)
    {
        return;
    }

    auto &target = active_page();
    const auto repair_begin = x_begin > 0 ? x_begin - 1 : 0;
    const auto repair_end = std::min<std::size_t>(width_, x_end + 1);
    for (auto y = y_begin; y < y_end; ++y)
    {
        auto cells = target.row_cells(y);
        for (auto x = x_begin; x < x_end; ++x)
        {
            const auto old = cells[x];
            cells[x] = cell::scalar(character, old.style(), cell_width::narrow, old.hyperlink(), old.flags());
        }
        if (x_begin != 0 || x_end != width_)
        {
            repair_wide_pairs(y, repair_begin, repair_end);
        }
        target.mark_dirty(y);
        target.mark_used(y, x_end);
    }
}

inline void screen_buffer::fill_attrs(interop::cell_rect area, std::uint16_t attributes) noexcept
{
    const auto x_begin = static_cast<std::size_t>(area.x);
    const auto y_begin = static_cast<std::size_t>(area.y);
    const auto x_end = std::min<std::size_t>(width_, x_begin + area.width);
    const auto y_end = std::min<std::size_t>(height_, y_begin + area.height);
    if (x_begin >= x_end || y_begin >= y_end)
    {
        return;
    }

    const auto style = style_for_legacy(attributes);
    auto &target = active_page();
    for (auto y = y_begin; y < y_end; ++y)
    {
        auto cells = target.row_cells(y);
        for (auto x = x_begin; x < x_end; ++x)
        {
            cells[x] = cells[x].with_style(style);
        }
        target.mark_dirty(y);
    }
}

inline cell_style screen_buffer::style_for_attributes(std::uint16_t attributes)
{
    return style_for_legacy(attributes);
}

inline void screen_buffer::set_attr(coord position, std::uint16_t attributes) noexcept
{
    if (position.x < 0 || position.y < 0 || static_cast<std::size_t>(position.x) >= width_ ||
        static_cast<std::size_t>(position.y) >= height_)
    {
        return;
    }
    auto &target = active_page().at(static_cast<std::size_t>(position.x), static_cast<std::size_t>(position.y));
    target = target.with_style(style_for_legacy(attributes));
    active_page().mark_dirty(static_cast<std::size_t>(position.y));
}

inline std::uint16_t screen_buffer::attr_at(coord position) const noexcept
{
    return char_info_at(position).attributes;
}

template <config::text_measurement Mode, bool AmbiguousIsWide>
inline screen_buffer::text_write_result screen_buffer::write_text_row(std::u16string_view text,
                                                                      std::span<const std::uint8_t> widths,
                                                                      cell_style style, bool wrap_at_eol,
                                                                      cell_hyperlink hyperlink) noexcept
{
    assert(!text.empty());
    assert(cursor_.x >= 0 && static_cast<std::size_t>(cursor_.x) < width_);
    assert(cursor_.y >= 0 && static_cast<std::size_t>(cursor_.y) < height_);
    text_write_result result;
    const bool has_widths = !widths.empty();

    if constexpr (Mode == config::text_measurement::graphemes || Mode == config::text_measurement::console)
    {
        for (const auto cluster : grapheme_range<Mode, AmbiguousIsWide>{text})
        {
            auto columns = static_cast<interop::column_count>(cluster.width);
            if (has_widths && result.consumed < widths.size())
            {
                columns = widths[result.consumed];
            }
            columns = std::max<interop::column_count>(columns, 1);
            if (!ensure_text_room(columns, wrap_at_eol, result))
            {
                break;
            }

            const std::u16string_view cluster_text{cluster.text.data(), cluster.text.size()};
            const bool wrote = cluster.has_primary()
                                   ? write_glyph(cursor_, cluster.primary(), columns, style, hyperlink)
                                   : write_glyph(cursor_, cluster_text, columns, style, hyperlink);
            if (!wrote)
            {
                result.row_end = true;
                break;
            }
            cursor_.x += columns;
            result.consumed += cluster.text.size();
        }
        finish_text_write(result);
        return result;
    }

    const auto text_size = text.size();
    std::size_t offset = 0;
    while (offset < text_size)
    {
        const auto decoded = next_codepoint(text, offset);
        auto columns = static_cast<interop::column_count>(
            has_widths ? (offset < widths.size() ? static_cast<int>(widths[offset]) : 1)
                       : codepoint_width<Mode, AmbiguousIsWide>(decoded.value));
        columns = std::max<interop::column_count>(columns, 1);
        if (!ensure_text_room(columns, wrap_at_eol, result))
        {
            break;
        }

        const auto width = columns >= 2 ? cell_width::wide : cell_width::narrow;
        if (!write_codepoint(static_cast<std::size_t>(cursor_.x), static_cast<std::size_t>(cursor_.y), decoded.value,
                             style, width, hyperlink))
        {
            result.row_end = true;
            break;
        }
        cursor_.x += columns;
        offset += decoded.units;
        result.consumed = offset;
    }
    finish_text_write(result);
    return result;
}

inline screen_buffer::text_write_result screen_buffer::write_console_text_row(std::u16string_view text,
                                                                              std::span<const std::uint8_t> widths,
                                                                              cell_style style, bool wrap_at_eol,
                                                                              cell_hyperlink hyperlink) noexcept
{
    return write_text_row<config::text_measurement::console, false>(text, widths, style, wrap_at_eol, hyperlink);
}

inline screen_buffer::text_write_result screen_buffer::write_grapheme_text_row(std::u16string_view text,
                                                                               std::span<const std::uint8_t> widths,
                                                                               bool ambiguous_is_wide, cell_style style,
                                                                               bool wrap_at_eol,
                                                                               cell_hyperlink hyperlink) noexcept
{
    return ambiguous_is_wide
               ? write_text_row<config::text_measurement::graphemes, true>(text, widths, style, wrap_at_eol, hyperlink)
               : write_text_row<config::text_measurement::graphemes, false>(text, widths, style, wrap_at_eol,
                                                                            hyperlink);
}

inline screen_buffer::text_write_result screen_buffer::write_wcswidth_text_row(std::u16string_view text,
                                                                               std::span<const std::uint8_t> widths,
                                                                               bool ambiguous_is_wide, cell_style style,
                                                                               bool wrap_at_eol,
                                                                               cell_hyperlink hyperlink) noexcept
{
    return ambiguous_is_wide
               ? write_text_row<config::text_measurement::wcswidth, true>(text, widths, style, wrap_at_eol, hyperlink)
               : write_text_row<config::text_measurement::wcswidth, false>(text, widths, style, wrap_at_eol, hyperlink);
}

inline screen_buffer::text_write_result screen_buffer::write_text_row_for(
    config::text_measurement measurement, bool ambiguous_is_wide, std::u16string_view text,
    std::span<const std::uint8_t> widths, cell_style style, bool wrap_at_eol, cell_hyperlink hyperlink) noexcept
{
    assert(!text.empty());

    switch (measurement)
    {
    case config::text_measurement::console:
        return write_console_text_row(text, widths, style, wrap_at_eol, hyperlink);
    case config::text_measurement::graphemes:
        return write_grapheme_text_row(text, widths, ambiguous_is_wide, style, wrap_at_eol, hyperlink);
    case config::text_measurement::wcswidth:
        return write_wcswidth_text_row(text, widths, ambiguous_is_wide, style, wrap_at_eol, hyperlink);
    }
    std::unreachable();
}

inline std::size_t screen_buffer::write_text_lines(std::u16string_view text, config::text_measurement measurement,
                                                   bool ambiguous_is_wide, cell_style style, bool wrap_at_eol,
                                                   interop::row_count scroll_top, interop::row_count scroll_bottom,
                                                   bool ascii, cell_hyperlink hyperlink) noexcept
{
    assert(scroll_top <= scroll_bottom);
    assert(scroll_bottom < height_);
    assert(cursor_.x >= 0 && static_cast<std::size_t>(cursor_.x) < width_);
    assert(cursor_.y >= 0 && static_cast<std::size_t>(cursor_.y) < height_);

    const auto scroll_region = interop::make_cell_rect(0, scroll_top, width_, scroll_bottom - scroll_top + 1);
    const auto scroll_line = [&] {
        if (scroll_top == 0 && static_cast<std::size_t>(scroll_bottom) + 1 == height_)
        {
            // 整屏滚动走 scroll_up：它是 O(1) 的行队列操作，并且会把顶行
            // 压入 history；scroll_region_up 会逐行搬 39 行且丢掉历史。
            scroll_up(1, style);
        }
        else
        {
            scroll_region_up(scroll_region, 1, style);
        }
        cursor_.x = 0;
        cursor_.y = static_cast<std::int32_t>(scroll_bottom);
    };

    const auto text_size = text.size();
    std::size_t written = 0;
    std::size_t offset = 0;
    while (offset < text_size)
    {
        auto segment_end = offset;
        while (segment_end < text_size && text[segment_end] != u'\r' && text[segment_end] != u'\n')
        {
            ++segment_end;
        }

        while (offset < segment_end)
        {
            const auto segment = text.substr(offset, segment_end - offset);
            const auto result =
                ascii ? write_text_row_ascii(segment, style, wrap_at_eol, hyperlink)
                      : write_text_row_for(measurement, ambiguous_is_wide, segment, {}, style, wrap_at_eol, hyperlink);
            written += result.consumed;
            offset += result.consumed;
            if (offset == segment_end || !result.needs_scroll)
            {
                break;
            }
            scroll_line();
        }

        if (offset < segment_end)
        {
            break;
        }

        if (segment_end >= text_size)
        {
            break;
        }

        cursor_.x = 0;
        if (text[segment_end] == u'\n')
        {
            ++cursor_.y;
            if (cursor_.y >= height_)
            {
                scroll_line();
            }
        }
        ++segment_end;
        ++written;
        offset = segment_end;
    }
    return written;
}

inline void screen_buffer::save_cursor() noexcept
{
    saved_cursor_ = cursor_;
    saved_cursor_valid_ = true;
}

inline bool screen_buffer::restore_cursor() noexcept
{
    if (!saved_cursor_valid_)
    {
        return false;
    }
    set_cursor_position(saved_cursor_);
    return true;
}

inline void screen_buffer::save_alternate_cursor() noexcept
{
    alternate_saved_cursor_ = cursor_;
    alternate_saved_cursor_valid_ = true;
}

inline bool screen_buffer::restore_alternate_cursor() noexcept
{
    if (!alternate_saved_cursor_valid_)
    {
        return false;
    }
    set_cursor_position(alternate_saved_cursor_);
    return true;
}

inline void screen_buffer::append_line(std::u16string_view text, cell_style style, config::text_measurement measurement,
                                       bool ambiguous_is_wide) noexcept
{
    assert(!text.empty());
    assert(cursor_.x >= 0 && static_cast<std::size_t>(cursor_.x) < width_);
    assert(cursor_.y >= 0 && static_cast<std::size_t>(cursor_.y) < height_);
    auto &cursor = cursor_;
    const auto next_line = [&] {
        if (cursor_.y >= height_ - 1)
        {
            scroll_up(1, style);
            cursor_.y = height_ - 1;
        }
        else
        {
            ++cursor_.y;
        }
        cursor_.x = 0;
    };

    if (cursor_.x != 0)
    {
        next_line();
    }

    while (!text.empty())
    {
        assert(cursor_.y >= 0);
        const auto result = write_text_row_for(measurement, ambiguous_is_wide, text, {}, style, true);
        text.remove_prefix(result.consumed);
        if (text.empty())
        {
            // A full-width line leaves the cursor at the beginning of the next
            // row; only advance when it is still inside the current row.
            if (!result.row_end || cursor_.x != 0)
            {
                next_line();
            }
            break;
        }
        if (result.needs_scroll)
        {
            scroll_up(1, style);
            cursor_.x = 0;
            cursor_.y = height_ - 1;
            continue;
        }
        assert(result.consumed != 0);
    }
}

inline bool screen_buffer::write_glyph(coord position, char16_t primary, interop::column_count columns,
                                       cell_style style, cell_hyperlink hyperlink, cell_flags flags) noexcept
{
    assert(position.x >= 0 && position.y >= 0);
    assert(static_cast<std::size_t>(position.x) < width_);
    assert(static_cast<std::size_t>(position.y) < height_);

    columns = std::max<interop::column_count>(columns, 1);
    const auto width = columns >= 2 ? cell_width::wide : cell_width::narrow;
    assert(width != cell_width::wide || static_cast<std::size_t>(position.x) + 1 < width_);
    // write_glyph 已断言过位置和 wide 的尾部空间，单码点路径不必再走 write_scalar
    // 的公开边界检查。
    if (width == cell_width::wide)
    {
        return write_wide_scalar(static_cast<std::size_t>(position.x), static_cast<std::size_t>(position.y), primary,
                                 style, hyperlink, flags);
    }
    write_cell(static_cast<std::size_t>(position.x), static_cast<std::size_t>(position.y),
               cell::scalar(primary, style, cell_width::narrow, hyperlink, flags));
    return true;
}

inline bool screen_buffer::write_glyph(coord position, std::u16string_view glyph, interop::column_count columns,
                                       cell_style style, cell_hyperlink hyperlink, cell_flags flags) noexcept
{
    assert(!glyph.empty());
    assert(position.x >= 0 && position.y >= 0);
    assert(static_cast<std::size_t>(position.x) < width_);
    assert(static_cast<std::size_t>(position.y) < height_);

    columns = std::max<interop::column_count>(columns, 1);
    const auto width = columns >= 2 ? cell_width::wide : cell_width::narrow;
    assert(width != cell_width::wide || static_cast<std::size_t>(position.x) + 1 < width_);
    return write_cluster(static_cast<std::size_t>(position.x), static_cast<std::size_t>(position.y),
                         std::span<const char16_t>{glyph.data(), glyph.size()}, style, width, hyperlink, flags);
}

inline void screen_buffer::copy_rect(interop::cell_rect source, interop::cell_rect clip, bool use_clip,
                                     coord destination) noexcept
{
    const auto left = std::max<std::int32_t>(static_cast<std::int32_t>(source.x), 0);
    const auto top = std::max<std::int32_t>(static_cast<std::int32_t>(source.y), 0);
    const auto right = std::min<std::int32_t>(static_cast<std::int32_t>(source.x + source.width), width_);
    const auto bottom = std::min<std::int32_t>(static_cast<std::int32_t>(source.y + source.height), height_);
    if (left >= right || top >= bottom)
    {
        return;
    }

    auto copy_left = left;
    auto copy_top = top;
    auto copy_right = right;
    auto copy_bottom = bottom;
    if (use_clip)
    {
        copy_left = std::max<std::int32_t>(copy_left, static_cast<std::int32_t>(clip.x));
        copy_top = std::max<std::int32_t>(copy_top, static_cast<std::int32_t>(clip.y));
        copy_right = std::min<std::int32_t>(copy_right, static_cast<std::int32_t>(clip.x + clip.width));
        copy_bottom = std::min<std::int32_t>(copy_bottom, static_cast<std::int32_t>(clip.y + clip.height));
    }
    if (copy_left >= copy_right || copy_top >= copy_bottom)
    {
        return;
    }

    const auto destination_x = destination.x + (copy_left - left);
    const auto destination_y = destination.y + (copy_top - top);
    copy_rect_rows(copy_left, copy_top, copy_right, copy_bottom, destination_x, destination_y,
                   destination_y > copy_top);
}
inline void screen_buffer::copy_rect_rows(std::int32_t copy_left, std::int32_t copy_top, std::int32_t copy_right,
                                          std::int32_t copy_bottom, std::int32_t destination_x,
                                          std::int32_t destination_y, bool descending) noexcept
{
    auto &target = active_page();
    for (auto row = 0; row < (copy_bottom - copy_top); ++row)
    {
        const auto source_y = descending ? copy_bottom - 1 - row : copy_top + row;
        const auto dest_y = destination_y + (source_y - copy_top);
        if (dest_y < 0 || dest_y >= height_)
        {
            continue;
        }

        const auto source_begin = std::max(copy_left, copy_left - destination_x);
        const auto source_end = std::min(copy_right, copy_left + width_ - destination_x);
        if (source_begin >= source_end)
        {
            continue;
        }

        const auto dest_x = static_cast<std::size_t>(destination_x + (source_begin - copy_left));
        const auto source_offset = static_cast<std::size_t>(source_begin);
        const auto count = static_cast<std::size_t>(source_end - source_begin);
        auto source_row = target.row_cells(static_cast<std::size_t>(source_y));
        auto dest_row = target.row_cells(static_cast<std::size_t>(dest_y));

        if (source_y == dest_y)
        {
            if (dest_x > source_offset)
            {
                std::copy_backward(source_row.begin() + static_cast<std::ptrdiff_t>(source_offset),
                                   source_row.begin() + static_cast<std::ptrdiff_t>(source_offset + count),
                                   dest_row.begin() + static_cast<std::ptrdiff_t>(dest_x + count));
            }
            else
            {
                std::copy_n(source_row.begin() + static_cast<std::ptrdiff_t>(source_offset), count,
                            dest_row.begin() + static_cast<std::ptrdiff_t>(dest_x));
            }
        }
        else
        {
            const auto &source_store = target.graphemes(static_cast<std::size_t>(source_y));
            auto &dest_store = target.graphemes(static_cast<std::size_t>(dest_y));
            for (std::size_t index = 0; index < count; ++index)
            {
                auto value = source_row[source_offset + index];
                if (value.has_cluster())
                {
                    const auto source = source_store.view(grapheme_store::ref{value.offset(), value.length()});
                    if (!source.empty() && dest_store.can_append(source.size()))
                    {
                        const auto ref = dest_store.append(source);
                        value = value.with_cluster_ref(ref.offset, ref.length);
                    }
                    else
                    {
                        value = cell::blank(value.style(), value.hyperlink());
                    }
                }
                dest_row[dest_x + index] = value;
            }
        }

        const auto repair_begin = dest_x > 0 ? dest_x - 1 : 0;
        const auto repair_end = std::min<std::size_t>(width_, dest_x + count + 1);
        repair_wide_pairs(static_cast<std::size_t>(dest_y), repair_begin, repair_end);
        target.mark_dirty(static_cast<std::size_t>(dest_y));
    }
}
inline void screen_buffer::fill_scroll_segment(std::int32_t x, std::int32_t y, std::int32_t width, char16_t fill_char,
                                               std::uint16_t fill_attr) noexcept
{
    if (width <= 0)
    {
        return;
    }
    const auto segment = interop::make_cell_rect(static_cast<std::size_t>(x), static_cast<std::size_t>(y),
                                                 static_cast<std::size_t>(width), 1);
    fill_chars(segment, fill_char);
    fill_attrs(segment, fill_attr);
}
inline void screen_buffer::scroll_rect(interop::cell_rect source, interop::cell_rect clip, bool use_clip,
                                       coord destination, char16_t fill_char, std::uint16_t fill_attr) noexcept
{
    const auto left = std::max<std::int32_t>(static_cast<std::int32_t>(source.x), 0);
    const auto top = std::max<std::int32_t>(static_cast<std::int32_t>(source.y), 0);
    const auto right = std::min<std::int32_t>(static_cast<std::int32_t>(source.x + source.width), width_);
    const auto bottom = std::min<std::int32_t>(static_cast<std::int32_t>(source.y + source.height), height_);
    if (left >= right || top >= bottom)
    {
        return;
    }

    auto copy_left = left;
    auto copy_top = top;
    auto copy_right = right;
    auto copy_bottom = bottom;
    if (use_clip)
    {
        copy_left = std::max<std::int32_t>(copy_left, static_cast<std::int32_t>(clip.x));
        copy_top = std::max<std::int32_t>(copy_top, static_cast<std::int32_t>(clip.y));
        copy_right = std::min<std::int32_t>(copy_right, static_cast<std::int32_t>(clip.x + clip.width));
        copy_bottom = std::min<std::int32_t>(copy_bottom, static_cast<std::int32_t>(clip.y + clip.height));
    }
    if (copy_left >= copy_right || copy_top >= copy_bottom)
    {
        return;
    }

    copy_rect(source, clip, use_clip, destination);

    const auto vertical = copy_bottom - copy_top;
    const auto horizontal = copy_right - copy_left;
    const auto dest_left = destination.x + (copy_left - left);
    const auto dest_top = destination.y + (copy_top - top);
    for (auto y = copy_top; y < copy_bottom; ++y)
    {
        if (y < dest_top || y >= dest_top + vertical)
        {
            fill_scroll_segment(copy_left, y, horizontal, fill_char, fill_attr);
            continue;
        }
        if (copy_left < dest_left)
        {
            fill_scroll_segment(copy_left, y, std::min(dest_left, copy_right) - copy_left, fill_char, fill_attr);
        }
        const auto right_start = std::max(dest_left + horizontal, copy_left);
        if (right_start < copy_right)
        {
            fill_scroll_segment(right_start, y, copy_right - right_start, fill_char, fill_attr);
        }
    }
}
inline void screen_buffer::scroll_up(std::size_t lines, cell_style fill_style)
{
    if (lines == 0 || height_ == 0)
    {
        return;
    }

    auto &target = active_page();
    lines = std::min<std::size_t>(lines, height_);

    for (std::size_t y = 0; y < lines; ++y)
    {
        auto &front = target.front_row();
        if (!alternate_active_ && history_limit_ != 0)
        {
            assert(front.state.used_columns <= std::numeric_limits<std::uint16_t>::max());
            history_.push_back(row_block{
                std::move(front.cells),
                row_state{line_flag_ops::without(front.state.flags, line_flag::dirty),
                          static_cast<std::uint16_t>(front.state.used_columns), front.state.command_exit_code},
                std::move(front.graphemes),
            });
            stamp_history_row(history_.back());
            ++history_appended_total_;
        }
        else if (!front.cells.empty())
        {
            spare_rows_.push_back(std::move(front.cells));
        }
        target.erase_front();
        if (!spare_rows_.empty())
        {
            auto row = std::move(spare_rows_.back());
            spare_rows_.pop_back();
            assert(row.size() == width_);
            reset_cells(row, width_, fill_style);
            target.push_row(std::move(row));
        }
        else
        {
            target.push_blank(fill_style);
        }
    }

    trim_history();
    pending_scroll_up_ += lines;
}

inline void screen_buffer::scroll_region_down(interop::cell_rect area, std::size_t lines, cell_style fill_style)
{
    if (lines == 0 || area.width == 0 || area.height == 0)
    {
        return;
    }

    const auto top = area.y;
    const auto bottom = std::min<std::size_t>(area.y + area.height, height_);
    const auto x_end = std::min<std::size_t>(width_, area.x + area.width);
    if (top >= bottom || area.x >= x_end)
    {
        return;
    }
    lines = std::min<std::size_t>(lines, bottom - top);
    auto &target = active_page();

    if (area.x == 0 && x_end == width_)
    {
        const auto begin = target.row_begin();
        const auto top_row = begin + static_cast<std::ptrdiff_t>(top);
        auto source = begin + static_cast<std::ptrdiff_t>(bottom - lines);
        auto destination = begin + static_cast<std::ptrdiff_t>(bottom);
        while (source != top_row)
        {
            --source;
            --destination;
            destination->cells = std::move(source->cells);
            destination->graphemes = std::move(source->graphemes);
            destination->state = source->state;
        }
        const auto blank_end = top_row + static_cast<std::ptrdiff_t>(lines);
        for (auto it = top_row; it != blank_end; ++it)
        {
            it->reset(width_, fill_style);
        }
    }
    else
    {
        copy_rect(interop::make_cell_rect(area.x, top, area.width, bottom - top - lines), interop::cell_rect{}, false,
                  coord{static_cast<std::int32_t>(area.x), static_cast<std::int32_t>(top + lines)});
        fill_rect(interop::make_cell_rect(area.x, top, area.width, lines), cell::blank(fill_style));
    }

    const auto begin = target.row_begin();
    const auto end = begin + static_cast<std::ptrdiff_t>(bottom);
    for (auto it = begin + static_cast<std::ptrdiff_t>(top); it != end; ++it)
    {
        target.mark_dirty(*it);
    }
}

inline void screen_buffer::scroll_region_up(interop::cell_rect area, std::size_t lines, cell_style fill_style)
{
    const auto x_end = std::min<std::size_t>(width_, area.x + area.width);
    const auto y_end = std::min<std::size_t>(height_, area.y + area.height);
    if (area.x >= x_end || area.y >= y_end || lines == 0)
    {
        return;
    }

    const auto region_height = y_end - area.y;
    lines = std::min(lines, region_height);
    auto &target = active_page();

    if (area.x == 0 && x_end == width_)
    {
        const auto begin = target.row_begin();
        auto source = begin + static_cast<std::ptrdiff_t>(area.y + lines);
        auto destination = begin + static_cast<std::ptrdiff_t>(area.y);
        const auto source_end = begin + static_cast<std::ptrdiff_t>(y_end);
        for (; source != source_end; ++source, ++destination)
        {
            destination->cells = std::move(source->cells);
            destination->graphemes = std::move(source->graphemes);
            destination->state = source->state;
        }
        const auto blank_end = source_end;
        for (auto it = blank_end - static_cast<std::ptrdiff_t>(lines); it != blank_end; ++it)
        {
            it->reset(width_, fill_style);
        }
    }
    else
    {
        const auto begin = target.row_begin();
        auto source = begin + static_cast<std::ptrdiff_t>(area.y + lines);
        auto destination = begin + static_cast<std::ptrdiff_t>(area.y);
        const auto source_end = begin + static_cast<std::ptrdiff_t>(y_end);
        for (; source != source_end; ++source, ++destination)
        {
            auto &source_store = source->graphemes;
            auto &dest_store = destination->graphemes;
            for (auto x = area.x; x < x_end; ++x)
            {
                auto value = source->cells[x];
                if (value.has_cluster())
                {
                    const auto source_cluster = source_store.view(grapheme_store::ref{value.offset(), value.length()});
                    if (!source_cluster.empty() && dest_store.can_append(source_cluster.size()))
                    {
                        const auto ref = dest_store.append(source_cluster);
                        value = value.with_cluster_ref(ref.offset, ref.length);
                    }
                    else
                    {
                        value = cell::blank(value.style(), value.hyperlink());
                    }
                }
                destination->cells[x] = value;
            }
        }
        const auto blank = cell::blank(fill_style);
        auto blank_row = begin + static_cast<std::ptrdiff_t>(y_end - lines);
        const auto blank_end = begin + static_cast<std::ptrdiff_t>(y_end);
        for (; blank_row != blank_end; ++blank_row)
        {
            std::fill(blank_row->cells.begin() + static_cast<std::ptrdiff_t>(area.x),
                      blank_row->cells.begin() + static_cast<std::ptrdiff_t>(x_end), blank);
        }
    }

    const auto begin = target.row_begin();
    const auto end = begin + static_cast<std::ptrdiff_t>(y_end);
    for (auto it = begin + static_cast<std::ptrdiff_t>(area.y); it != end; ++it)
    {
        target.mark_dirty(*it);
        target.mark_used(*it, x_end);
    }
}

inline const row_block &screen_buffer::virtual_row_block(std::size_t virtual_row) const noexcept
{
    const auto history_rows = history_.size();
    assert(virtual_row < history_rows + main_.height());
    return virtual_row < history_rows ? history_[virtual_row] : main_.block(virtual_row - history_rows);
}

inline std::size_t screen_buffer::logical_line_start(std::size_t virtual_row) const noexcept
{
    const auto total_rows = history_.size() + main_.height();
    assert(virtual_row < total_rows);
    while (virtual_row > 0)
    {
        const auto current_flags = virtual_row_block(virtual_row).state.flags;
        const auto previous_flags = virtual_row_block(virtual_row - 1).state.flags;
        if (!line_flag_ops::has(current_flags, line_flag::wrapped) &&
            !line_flag_ops::has(previous_flags, line_flag::wrap))
        {
            break;
        }
        --virtual_row;
    }
    return virtual_row;
}

inline std::pair<std::size_t, std::size_t> screen_buffer::reflow_source_cursor() const noexcept
{
    const auto history_rows = history_.size();
    const auto main_rows = static_cast<std::size_t>(main_.height());
    const auto cursor_y =
        static_cast<std::size_t>(std::clamp<std::int32_t>(cursor_.y, 0, static_cast<std::int32_t>(main_rows) - 1));
    const auto cursor_row = history_rows + cursor_y;
    auto cursor_column =
        static_cast<std::size_t>(std::clamp<std::int32_t>(cursor_.x, 0, static_cast<std::int32_t>(main_.width()) - 1));
    while (cursor_column > 0 && virtual_row_block(cursor_row).cells[cursor_column].is_continuation())
    {
        --cursor_column;
    }
    return {cursor_row, cursor_column};
}

inline std::size_t screen_buffer::reflow_group_end(std::size_t start, std::size_t last) const noexcept
{
    auto end = start + 1;
    while (end < last)
    {
        const auto current_flags = virtual_row_block(end).state.flags;
        const auto previous_flags = virtual_row_block(end - 1).state.flags;
        if (!line_flag_ops::has(current_flags, line_flag::wrapped) &&
            !line_flag_ops::has(previous_flags, line_flag::wrap))
        {
            break;
        }
        ++end;
    }
    return end;
}

inline row_block screen_buffer::make_reflow_row(std::size_t width, cell_style fill_style, line_flags flags,
                                                std::int32_t command_exit_code) const noexcept
{
    row_block row;
    row.reset(width, fill_style);
    row.state.flags = flags;
    row.state.command_exit_code = command_exit_code;
    return row;
}

inline row_block screen_buffer::make_reflow_group_row(std::size_t start, std::size_t width, cell_style fill_style,
                                                      line_flags &base_flags,
                                                      std::int32_t &base_exit_code) const noexcept
{
    const auto &first_row = virtual_row_block(start);
    base_flags =
        first_row.state.flags & ~(line_flag_ops::raw(line_flag::wrap) | line_flag_ops::raw(line_flag::wrapped) |
                                  line_flag_ops::raw(line_flag::dirty));
    base_exit_code = first_row.state.command_exit_code;
    return make_reflow_row(width, fill_style, base_flags, base_exit_code);
}

inline void screen_buffer::wrap_reflow_row(row_block &current, std::size_t target_columns, std::size_t width,
                                           cell_style fill_style, line_flags base_flags, std::int32_t base_exit_code,
                                           bizwen::deque<row_block> &rows)
{
    current.state.used_columns = static_cast<interop::compact_column_count>(target_columns);
    current.state.flags |= line_flag_ops::raw(line_flag::wrap);
    rows.push_back(std::move(current));
    stamp_history_row(rows.back());
    current = make_reflow_row(width, fill_style, base_flags | line_flag_ops::raw(line_flag::wrapped), base_exit_code);
}

inline void screen_buffer::copy_reflow_cluster(row_block &current, cell &value, const row_block &source) const noexcept
{
    if (!value.has_cluster())
    {
        return;
    }
    const auto cluster = source.graphemes.view(grapheme_store::ref{value.offset(), value.length()});
    if (!current.graphemes.can_append(cluster.size()))
    {
        value = cell::blank(value.style(), value.hyperlink());
        return;
    }
    const auto ref = current.graphemes.append(cluster);
    value = value.with_cluster_ref(ref.offset, ref.length);
}

inline void screen_buffer::write_reflow_cell(row_block &current, std::size_t target_columns, std::size_t width,
                                             const cell &value, std::size_t columns, bool cursor_here,
                                             bizwen::deque<row_block> &rows, bool &cursor_found,
                                             std::size_t &cursor_result_row, std::size_t &cursor_result_column)
{
    current.cells[target_columns] = value;
    if (columns == 2 && target_columns + 1 < width)
    {
        current.cells[target_columns + 1] = cell::tail(value.style(), value.hyperlink(), value.flags());
    }
    if (cursor_here)
    {
        cursor_found = true;
        cursor_result_row = rows.size();
        cursor_result_column = target_columns;
    }
}

inline void screen_buffer::prepare_reflow_cell(row_block &current, std::size_t &target_columns, std::size_t width,
                                               cell_style fill_style, line_flags base_flags,
                                               std::int32_t base_exit_code, cell &value, std::size_t &columns,
                                               bizwen::deque<row_block> &rows)
{
    if (target_columns + columns <= width)
    {
        return;
    }
    if (target_columns == 0)
    {
        value = cell::blank(value.style(), value.hyperlink());
        columns = 1;
        return;
    }
    wrap_reflow_row(current, target_columns, width, fill_style, base_flags, base_exit_code, rows);
    target_columns = 0;
}

inline void screen_buffer::append_reflow_cell(row_block &current, std::size_t &target_columns, std::size_t width,
                                              cell_style fill_style, line_flags base_flags, std::int32_t base_exit_code,
                                              const row_block &source, std::size_t x, bool cursor_here,
                                              bizwen::deque<row_block> &rows, bool &cursor_found,
                                              std::size_t &cursor_result_row, std::size_t &cursor_result_column,
                                              bool &content_found, std::size_t &content_row,
                                              std::size_t &content_column)
{
    if (source.cells[x].is_continuation())
    {
        return;
    }
    auto value = source.cells[x];
    auto columns = value.is_wide() ? std::size_t{2} : std::size_t{1};
    prepare_reflow_cell(current, target_columns, width, fill_style, base_flags, base_exit_code, value, columns, rows);
    assert(target_columns < width);
    copy_reflow_cluster(current, value, source);
    write_reflow_cell(current, target_columns, width, value, columns, cursor_here, rows, cursor_found,
                      cursor_result_row, cursor_result_column);
    if (cursor_here || !source.cells[x].is_blank())
    {
        content_found = true;
        content_row = rows.size();
        content_column = target_columns + columns;
    }
    target_columns += columns;
}

inline void screen_buffer::mark_reflow_source_row(std::size_t row, std::size_t marker_source_row,
                                                  bizwen::deque<row_block> &rows, std::size_t target_columns,
                                                  bool &content_found, std::size_t &content_row,
                                                  std::size_t &content_column, bool &marker_found,
                                                  std::size_t &marker_result_row)
{
    if (row != marker_source_row)
    {
        return;
    }
    marker_found = true;
    marker_result_row = rows.size();
    content_found = true;
    content_row = rows.size();
    content_column = target_columns;
}

inline void screen_buffer::finish_reflow_source_row(bool cursor_line, std::size_t row, std::size_t cursor_row,
                                                    std::size_t target_columns, bizwen::deque<row_block> &rows,
                                                    bool &cursor_found, std::size_t &cursor_result_row,
                                                    std::size_t &cursor_result_column, bool &content_found,
                                                    std::size_t &content_row, std::size_t &content_column)
{
    if (cursor_found || !cursor_line || row != cursor_row)
    {
        return;
    }
    cursor_result_row = rows.size();
    cursor_result_column = target_columns;
    cursor_found = true;
    content_found = true;
    content_row = rows.size();
    content_column = target_columns;
}

inline void screen_buffer::append_reflow_source_row(
    row_block &current, std::size_t &target_columns, std::size_t width, cell_style fill_style, line_flags base_flags,
    std::int32_t base_exit_code, std::size_t row, bool cursor_line, std::size_t cursor_row, std::size_t cursor_column,
    bizwen::deque<row_block> &rows, bool &cursor_found, std::size_t &cursor_result_row,
    std::size_t &cursor_result_column, bool &content_found, std::size_t &content_row, std::size_t &content_column,
    std::size_t marker_source_row, bool &marker_found, std::size_t &marker_result_row)
{
    mark_reflow_source_row(row, marker_source_row, rows, target_columns, content_found, content_row, content_column,
                           marker_found, marker_result_row);
    const auto &source = virtual_row_block(row);
    assert(source.state.used_columns <= source.cells.size());
    const auto stop = static_cast<std::size_t>(source.state.used_columns);
    for (std::size_t x = 0; x < stop; ++x)
    {
        append_reflow_cell(current, target_columns, width, fill_style, base_flags, base_exit_code, source, x,
                           cursor_line && row == cursor_row && x == cursor_column, rows, cursor_found,
                           cursor_result_row, cursor_result_column, content_found, content_row, content_column);
    }
    finish_reflow_source_row(cursor_line, row, cursor_row, target_columns, rows, cursor_found, cursor_result_row,
                             cursor_result_column, content_found, content_row, content_column);
}

inline void screen_buffer::append_blank_reflow_group(bizwen::deque<row_block> &rows, std::size_t group_start_rows,
                                                     std::size_t width, cell_style fill_style, line_flags base_flags,
                                                     std::int32_t base_exit_code)
{
    assert(group_start_rows <= rows.size());
    auto size = rows.size();
    while (size > group_start_rows)
    {
        rows.pop_back();
        --size;
    }
    auto row = make_reflow_row(width, fill_style, base_flags, base_exit_code);
    rows.push_back(std::move(row));
    stamp_history_row(rows.back());
}

inline void screen_buffer::trim_reflow_group(bizwen::deque<row_block> &rows, row_block &current,
                                             std::size_t content_row, std::size_t content_column)
{
    const auto initial_size = rows.size();
    assert(content_row <= initial_size);
    if (content_row == initial_size)
    {
        current.state.used_columns = static_cast<interop::compact_column_count>(content_column);
        rows.push_back(std::move(current));
        stamp_history_row(rows.back());
        return;
    }
    assert(content_row < initial_size);
    auto size = initial_size;
    while (size > content_row + 1)
    {
        rows.pop_back();
        --size;
    }
    auto &row = rows[content_row];
    row.state.used_columns = static_cast<interop::compact_column_count>(content_column);
    row.state.flags &= ~line_flag_ops::raw(line_flag::wrap);
}

inline void screen_buffer::finish_reflow_group(bizwen::deque<row_block> &rows, std::size_t group_start_rows,
                                               std::size_t width, cell_style fill_style, line_flags base_flags,
                                               std::int32_t base_exit_code, row_block &current, bool content_found,
                                               std::size_t content_row, std::size_t content_column,
                                               bool &group_has_content, std::size_t &group_content_row)
{
    if (!content_found)
    {
        append_blank_reflow_group(rows, group_start_rows, width, fill_style, base_flags, base_exit_code);
        group_has_content = false;
        group_content_row = 0;
        return;
    }
    trim_reflow_group(rows, current, content_row, content_column);
    group_has_content = true;
    group_content_row = content_row;
}

inline void screen_buffer::append_reflow_group(std::size_t start, std::size_t end, std::size_t width,
                                               cell_style fill_style, bool include_cursor, std::size_t cursor_row,
                                               std::size_t cursor_column, bizwen::deque<row_block> &rows,
                                               bool &cursor_found, std::size_t &cursor_result_row,
                                               std::size_t &cursor_result_column, bool &group_has_content,
                                               std::size_t &group_content_row, std::size_t marker_source_row,
                                               bool &marker_found, std::size_t &marker_result_row)
{
    const auto group_start_rows = rows.size();
    line_flags base_flags{};
    std::int32_t base_exit_code{};
    auto current = make_reflow_group_row(start, width, fill_style, base_flags, base_exit_code);
    auto target_columns = std::size_t{};
    bool content_found{};
    std::size_t content_row{}, content_column{};
    const auto cursor_line = include_cursor && cursor_row >= start && cursor_row < end;
    for (std::size_t row = start; row < end; ++row)
    {
        append_reflow_source_row(current, target_columns, width, fill_style, base_flags, base_exit_code, row,
                                 cursor_line, cursor_row, cursor_column, rows, cursor_found, cursor_result_row,
                                 cursor_result_column, content_found, content_row, content_column, marker_source_row,
                                 marker_found, marker_result_row);
    }
    finish_reflow_group(rows, group_start_rows, width, fill_style, base_flags, base_exit_code, current, content_found,
                        content_row, content_column, group_has_content, group_content_row);
}
inline void screen_buffer::trim_reflow_range(bizwen::deque<row_block> &rows, std::size_t base_rows, bool any_content,
                                             std::size_t last_content_row)
{
    const auto keep_through = any_content ? last_content_row + 1 : base_rows + 1;
    auto size = rows.size();
    while (size > keep_through)
    {
        rows.pop_back();
        --size;
    }
    assert(size > base_rows);
}

inline void screen_buffer::reflow_range_append(std::size_t first, std::size_t last, std::size_t width,
                                               cell_style fill_style, bool include_cursor, std::size_t cursor_row,
                                               std::size_t cursor_column, std::size_t marker_source_row,
                                               bool &marker_found, std::size_t &marker_result_row,
                                               bool trim_trailing_blank, bizwen::deque<row_block> &rows,
                                               bool &cursor_found, std::size_t &cursor_result_row,
                                               std::size_t &cursor_result_column)
{
    assert(first < last);
    const auto base_rows = rows.size();
    bool any_content{};
    std::size_t last_content_row{};
    for (std::size_t start = first; start < last;)
    {
        const auto end = reflow_group_end(start, last);
        bool group_has_content{};
        std::size_t group_content_row{};
        append_reflow_group(start, end, width, fill_style, include_cursor, cursor_row, cursor_column, rows,
                            cursor_found, cursor_result_row, cursor_result_column, group_has_content, group_content_row,
                            marker_source_row, marker_found, marker_result_row);
        if (group_has_content)
        {
            any_content = true;
            last_content_row = group_content_row;
        }
        start = end;
    }
    if (trim_trailing_blank)
    {
        trim_reflow_range(rows, base_rows, any_content, last_content_row);
    }
    assert(rows.size() > base_rows);
}

inline void screen_buffer::reflow_range(std::size_t first, std::size_t last, std::size_t width, cell_style fill_style,
                                        bool include_cursor, std::size_t cursor_row, std::size_t cursor_column,
                                        std::size_t marker_source_row, bool &marker_found,
                                        std::size_t &marker_result_row, bizwen::deque<row_block> &rows,
                                        bool &cursor_found, std::size_t &cursor_result_row,
                                        std::size_t &cursor_result_column)
{
    rows.clear();
    cursor_found = false;
    cursor_result_row = 0;
    cursor_result_column = 0;
    marker_found = false;
    marker_result_row = 0;
    reflow_range_append(first, last, width, fill_style, include_cursor, cursor_row, cursor_column, marker_source_row,
                        marker_found, marker_result_row, true, rows, cursor_found, cursor_result_row,
                        cursor_result_column);
    assert(!rows.empty());
}
inline void screen_buffer::prepend_reflow_segment(bizwen::deque<row_block> &rows, std::size_t segment_start,
                                                  bool &cursor_found, std::size_t &cursor_result_row,
                                                  bool &marker_found, std::size_t &marker_result_row)
{
    const auto total_rows = rows.size();
    assert(segment_start <= total_rows);
    const auto segment_rows = total_rows - segment_start;
    if (segment_rows == 0)
    {
        return;
    }
    const auto cursor_in_segment = cursor_found && cursor_result_row >= segment_start;
    const auto marker_in_segment = marker_found && marker_result_row >= segment_start;
    for (std::size_t x = 0; x < segment_rows; ++x)
    {
        auto row = std::move(rows.back());
        rows.pop_back();
        rows.push_front(std::move(row));
    }
    if (cursor_found)
    {
        cursor_result_row = cursor_in_segment ? cursor_result_row - segment_start : cursor_result_row + segment_rows;
    }
    if (marker_found)
    {
        marker_result_row = marker_in_segment ? marker_result_row - segment_start : marker_result_row + segment_rows;
    }
}

inline void screen_buffer::prepend_old_history_rows(bizwen::deque<row_block> &rows, std::size_t first, std::size_t last,
                                                    bool &cursor_found, std::size_t &cursor_result_row,
                                                    bool &marker_found, std::size_t &marker_result_row)
{
    assert(first <= last);
    assert(last <= history_.size());
    const auto count = last - first;
    const auto begin = history_.begin();
    auto source = begin + static_cast<std::ptrdiff_t>(last);
    const auto stop = begin + static_cast<std::ptrdiff_t>(first);
    while (source != stop)
    {
        --source;
        rows.push_front(std::move(*source));
    }
    if (cursor_found)
    {
        cursor_result_row += count;
    }
    if (marker_found)
    {
        marker_result_row += count;
    }
}

inline std::size_t screen_buffer::trim_reflow_history(bizwen::deque<row_block> &rows, std::size_t height,
                                                      bool &cursor_found, std::size_t &cursor_result_row) const noexcept
{
    const auto row_count = rows.size();
    const auto active_rows = std::min(height, row_count);
    auto history_count = row_count - active_rows;
    if (history_count > history_limit_)
    {
        const auto drop = history_count - history_limit_;
        for (std::size_t x = 0; x < drop; ++x)
        {
            rows.pop_front();
        }
        if (cursor_found)
        {
            cursor_result_row = cursor_result_row >= drop ? cursor_result_row - drop : 0;
        }
        history_count -= drop;
    }
    return history_count;
}

inline bool screen_buffer::row_has_reflow_content(const row_block &row) const noexcept
{
    const auto stop = static_cast<std::size_t>(row.state.used_columns);
    assert(stop <= row.cells.size());
    for (std::size_t x = 0; x < stop; ++x)
    {
        const auto &cell = row.cells[x];
        if (cell.is_blank())
        {
            continue;
        }
        assert(!cell.is_continuation());
        return true;
    }
    return false;
}

inline void screen_buffer::trim_same_width_trailing_blank_rows(bizwen::deque<row_block> &rows,
                                                               std::size_t minimum_rows) noexcept
{
    assert(minimum_rows != 0 && minimum_rows <= rows.size());
    while (rows.size() > minimum_rows && !row_has_reflow_content(rows.back()))
    {
        rows.pop_back();
    }
}

inline void screen_buffer::update_reflow_cursor(std::size_t cursor_result_row, std::size_t cursor_result_column,
                                                std::size_t history_count, std::size_t width, std::size_t height,
                                                bool map_cursor) noexcept
{
    if (map_cursor && cursor_result_row >= history_count)
    {
        cursor_ = coord{static_cast<std::int32_t>(std::min(cursor_result_column, width - 1)),
                        static_cast<std::int32_t>(std::min(cursor_result_row - history_count, height - 1))};
        return;
    }
    cursor_ = coord{std::clamp<std::int32_t>(cursor_.x, 0, static_cast<std::int32_t>(width) - 1),
                    std::clamp<std::int32_t>(cursor_.y, 0, static_cast<std::int32_t>(height) - 1)};
}

inline void screen_buffer::install_reflow_main(interop::cell_extent size, cell_style fill_style, bool reset_alternate,
                                               bizwen::deque<row_block> &rows, std::size_t active_rows) noexcept
{
    main_.install_rows(size, fill_style, rows, active_rows);
    if (reset_alternate)
    {
        alternate_.reset(size, fill_style);
    }
    width_ = size.columns;
    height_ = size.rows;
}

inline void screen_buffer::move_existing_rows(bizwen::deque<row_block> &rows)
{
    for (auto &row : history_)
    {
        rows.push_back(std::move(row));
        stamp_history_row(rows.back());
    }
    for (auto it = main_.row_begin(); it != main_.row_end(); ++it)
    {
        rows.push_back(std::move(*it));
        stamp_history_row(rows.back());
    }
}

inline void screen_buffer::commit_reflow_history(bizwen::deque<row_block> &rows, std::size_t history_count)
{
    clear_history();
    history_ = std::move(rows);
    history_appended_total_ += history_count;
}

inline void screen_buffer::repack_rows_same_width(interop::cell_extent size, cell_style fill_style,
                                                  bool reset_alternate, bool map_cursor)
{
    const auto width = static_cast<std::size_t>(size.columns);
    const auto height = static_cast<std::size_t>(size.rows);
    const auto old_height = static_cast<std::size_t>(main_.height());
    const auto old_history_rows = history_.size();
    const auto source_cursor = reflow_source_cursor();
    bizwen::deque<row_block> rows;
    move_existing_rows(rows);
    spare_rows_.clear();
    if (height < old_height)
    {
        const auto minimum_rows = map_cursor ? source_cursor.first + 1 : old_history_rows + 1;
        trim_same_width_trailing_blank_rows(rows, minimum_rows);
    }
    const auto row_count = rows.size();
    const auto active_rows = std::min(height, row_count);
    auto cursor_row = source_cursor.first;
    bool cursor_found{true};
    const auto history_count = trim_reflow_history(rows, height, cursor_found, cursor_row);
    assert(rows.size() == active_rows + history_count);
    install_reflow_main(size, fill_style, reset_alternate, rows, active_rows);
    assert(rows.size() == history_count);
    commit_reflow_history(rows, history_count);
    assert(cursor_found);
    update_reflow_cursor(cursor_row, source_cursor.second, history_count, width, height, map_cursor);
    view_.clamp_to_buffer(buffer_size());
    history_reflow_fill_style_ = fill_style;
}

inline std::size_t screen_buffer::full_reflow_lock_marker() const noexcept
{
    const auto lock_top = history_lock_top_;
    if (lock_top == 0)
    {
        return std::numeric_limits<std::size_t>::max();
    }
    const auto top = static_cast<std::size_t>(lock_top - 1);
    if (top >= history_.size())
    {
        return std::numeric_limits<std::size_t>::max();
    }
    return logical_line_start(top);
}

inline std::size_t screen_buffer::reflow_lock_after_trim(bool marker_found, std::size_t marker_row, std::size_t dropped,
                                                         std::size_t history_count) noexcept
{
    if (!marker_found || marker_row < dropped)
    {
        return 0;
    }
    const auto row = marker_row - dropped;
    return row < history_count ? row + 1 : 0;
}

inline void screen_buffer::install_full_reflow(interop::cell_extent size, cell_style fill_style, bool reset_alternate,
                                               bool map_cursor, bizwen::deque<row_block> &rows,
                                               std::size_t history_count, std::size_t active_rows,
                                               std::size_t cursor_result_row, std::size_t cursor_result_column,
                                               std::size_t lock_top)
{
    install_reflow_main(size, fill_style, reset_alternate, rows, active_rows);
    assert(rows.size() == history_count);
    commit_reflow_history(rows, history_count);
    update_reflow_cursor(cursor_result_row, cursor_result_column, history_count, static_cast<std::size_t>(size.columns),
                         static_cast<std::size_t>(size.rows), map_cursor);
    view_.clamp_to_buffer(buffer_size());
    history_lock_top_ = interop::to_history_row_count(lock_top);
    history_reflow_fill_style_ = fill_style;
}

inline void screen_buffer::reflow_all_rows(interop::cell_extent size, cell_style fill_style, bool reset_alternate,
                                           bool map_cursor, bool preserve_lock)
{
    if (size.columns == main_.width() && !history_stale_)
    {
        repack_rows_same_width(size, fill_style, reset_alternate, map_cursor);
        return;
    }
    const auto width = static_cast<std::size_t>(size.columns), height = static_cast<std::size_t>(size.rows);
    const auto total_rows = history_.size() + static_cast<std::size_t>(main_.height());
    assert(width != 0 && height != 0 && total_rows != 0);
    spare_rows_.clear();
    const auto source_cursor = reflow_source_cursor();
    const auto marker_source = preserve_lock ? full_reflow_lock_marker() : std::numeric_limits<std::size_t>::max();
    bizwen::deque<row_block> rows;
    bool cursor_found{}, marker_found{};
    std::size_t cursor_row{}, cursor_column{}, marker_row{};
    reflow_range(0, total_rows, width, fill_style, true, source_cursor.first, source_cursor.second, marker_source,
                 marker_found, marker_row, rows, cursor_found, cursor_row, cursor_column);
    assert(!rows.empty() && cursor_found);
    const auto row_count = rows.size(), active_rows = std::min(height, row_count),
               history_before = row_count - active_rows;
    const auto history_count = trim_reflow_history(rows, height, cursor_found, cursor_row);
    const auto dropped = history_before - history_count;
    const auto lock_top = preserve_lock ? reflow_lock_after_trim(marker_found, marker_row, dropped, history_count) : 0;
    install_full_reflow(size, fill_style, reset_alternate, map_cursor, rows, history_count, active_rows, cursor_row,
                        cursor_column, lock_top);
}
inline std::size_t screen_buffer::reflow_tail_for_visible(
    std::size_t width, std::size_t height, std::size_t old_history_rows, std::size_t old_total_rows,
    std::size_t marker_source, bool map_cursor, std::pair<std::size_t, std::size_t> cursor_source,
    cell_style fill_style, bizwen::deque<row_block> &rows, bool &cursor_found, std::size_t &cursor_row,
    std::size_t &cursor_column, bool &marker_found, std::size_t &marker_row)
{
    auto tail_start = logical_line_start(old_history_rows);
    reflow_range_append(tail_start, old_total_rows, width, fill_style, map_cursor, cursor_source.first,
                        cursor_source.second, marker_source, marker_found, marker_row, true, rows, cursor_found,
                        cursor_row, cursor_column);
    auto row_count = rows.size();
    while (row_count < height && tail_start > 0)
    {
        const auto target = logical_line_start(tail_start - 1);
        const auto base = row_count;
        reflow_range_append(target, tail_start, width, fill_style, false, 0, 0, marker_source, marker_found, marker_row,
                            false, rows, cursor_found, cursor_row, cursor_column);
        row_count = rows.size();
        prepend_reflow_segment(rows, base, cursor_found, cursor_row, marker_found, marker_row);
        tail_start = target;
    }
    return tail_start;
}

inline std::size_t screen_buffer::reflow_visible_segment(std::size_t width, std::size_t height,
                                                         std::size_t visible_rows, std::size_t v_group_start,
                                                         std::size_t tail_start, cell_style fill_style,
                                                         bizwen::deque<row_block> &rows, bool &cursor_found,
                                                         std::size_t &cursor_row, std::size_t &cursor_column)
{
    const auto base_v = rows.size();
    const auto target_rows = std::max(visible_rows, height);
    auto start = v_group_start;
    while (start < tail_start && rows.size() - base_v < target_rows)
    {
        const auto end = reflow_group_end(start, tail_start);
        bool group_has_content{};
        std::size_t group_content_row{};
        bool unused_marker_found{};
        std::size_t unused_marker_row{};
        append_reflow_group(start, end, width, fill_style, false, 0, 0, rows, cursor_found, cursor_row, cursor_column,
                            group_has_content, group_content_row, std::numeric_limits<std::size_t>::max(),
                            unused_marker_found, unused_marker_row);
        start = end;
    }
    return start;
}

inline void screen_buffer::prepend_visible_h_history(bizwen::deque<row_block> &rows, std::size_t v_group_start,
                                                     std::size_t v_end, std::size_t tail_start, bool separate_v,
                                                     std::size_t v_segment_rows, bool &cursor_found,
                                                     std::size_t &cursor_row, bool &marker_found,
                                                     std::size_t &marker_row)
{
    if (!separate_v)
    {
        prepend_old_history_rows(rows, 0, tail_start, cursor_found, cursor_row, marker_found, marker_row);
        return;
    }
    if (v_end < tail_start)
    {
        prepend_old_history_rows(rows, v_end, tail_start, cursor_found, cursor_row, marker_found, marker_row);
    }
    prepend_reflow_segment(rows, rows.size() - v_segment_rows, cursor_found, cursor_row, marker_found, marker_row);
    prepend_old_history_rows(rows, 0, v_group_start, cursor_found, cursor_row, marker_found, marker_row);
}

inline void screen_buffer::set_visible_history_lock(std::size_t history_count, bool v_in_history, bool separate_v,
                                                    std::size_t v_group_start, std::size_t v_end,
                                                    std::size_t tail_start, bool marker_found, std::size_t marker_row,
                                                    std::size_t old_width, std::size_t width)
{
    bool v_line_in_history{};
    std::size_t v_line_row{};
    if (v_in_history)
    {
        v_line_row = separate_v ? v_group_start : marker_row;
        assert(separate_v || marker_found);
        v_line_in_history = v_line_row < history_count;
    }
    history_lock_top_ = v_line_in_history ? interop::to_history_row_count(v_line_row + 1) : history_view_top{};
    const auto all_history_reflowed =
        v_in_history && separate_v ? v_group_start == 0 && v_end >= tail_start : tail_start == 0;
    if (old_width != width)
    {
        history_stale_ = !all_history_reflowed;
    }
    else if (all_history_reflowed)
    {
        history_stale_ = false;
    }
    if (history_.empty())
    {
        history_stale_ = false;
        history_lock_top_ = 0;
    }
}

inline void screen_buffer::update_visible_history_cursor(bool map_cursor, bool cursor_found, std::size_t cursor_row,
                                                         std::size_t cursor_column, std::size_t history_count,
                                                         std::size_t active_rows, std::size_t width, std::size_t height)
{
    if (map_cursor)
    {
        assert(cursor_found);
        if (cursor_row >= history_count && cursor_row < history_count + active_rows)
        {
            cursor_ = coord{static_cast<std::int32_t>(std::min(cursor_column, width - 1)),
                            static_cast<std::int32_t>(cursor_row - history_count)};
            return;
        }
    }
    cursor_ = coord{std::clamp<std::int32_t>(cursor_.x, 0, static_cast<std::int32_t>(width) - 1),
                    std::clamp<std::int32_t>(cursor_.y, 0, static_cast<std::int32_t>(height) - 1)};
}

inline void screen_buffer::finish_visible_history_reflow(
    std::size_t width, std::size_t height, std::size_t visible_rows, bool v_in_history, bool separate_v,
    std::size_t v_group_start, std::size_t v_end, std::size_t tail_start, bool marker_found, std::size_t marker_row,
    bool cursor_found, std::size_t cursor_row, std::size_t cursor_column, bool map_cursor, std::size_t old_width,
    interop::cell_extent size, cell_style fill_style, bool reset_alternate, bizwen::deque<row_block> &rows)
{
    const auto row_count = rows.size();
    const auto active_rows = std::min(height, row_count);
    const auto history_count = row_count - active_rows;
    install_reflow_main(size, fill_style, reset_alternate, rows, active_rows);
    assert(rows.size() == history_count);
    history_ = std::move(rows);
    set_visible_history_lock(history_count, v_in_history, separate_v, v_group_start, v_end, tail_start, marker_found,
                             marker_row, old_width, width);
    update_visible_history_cursor(map_cursor, cursor_found, cursor_row, cursor_column, history_count, active_rows,
                                  width, height);
    spare_rows_.clear();
    ++history_layout_generation_;
    ++history_reflow_generation_;
    view_.clamp_to_buffer(buffer_size());
    history_reflow_fill_style_ = fill_style;
    trim_history();
}

inline void screen_buffer::reflow_visible_history(interop::cell_extent size, cell_style fill_style,
                                                  interop::row_window visible, bool reset_alternate, bool map_cursor)
{
    const auto width = static_cast<std::size_t>(size.columns), height = static_cast<std::size_t>(size.rows);
    const auto old_history_rows = history_.size(),
               old_total_rows = old_history_rows + static_cast<std::size_t>(main_.height());
    const auto visible_top = static_cast<std::size_t>(visible.top),
               visible_rows = static_cast<std::size_t>(visible.rows);
    assert(width != 0 && height != 0);
    assert(visible_rows == 0 || visible_top < old_total_rows);
    const auto v_in_history = visible_rows != 0 && visible_top < old_history_rows;
    const auto v_group_start = v_in_history ? logical_line_start(visible_top) : std::size_t{0};
    const auto marker_source = v_in_history ? v_group_start : std::numeric_limits<std::size_t>::max();
    const auto old_width = static_cast<std::size_t>(main_.width());
    const auto cursor_source = reflow_source_cursor();
    bizwen::deque<row_block> rows;
    bool cursor_found{};
    std::size_t cursor_row{}, cursor_column{};
    bool marker_found{};
    std::size_t marker_row{};
    const auto tail_start = reflow_tail_for_visible(width, height, old_history_rows, old_total_rows, marker_source,
                                                    map_cursor, cursor_source, fill_style, rows, cursor_found,
                                                    cursor_row, cursor_column, marker_found, marker_row);
    const auto separate_v = v_in_history && v_group_start < tail_start;
    auto v_end = v_group_start;
    auto v_segment_rows = std::size_t{};
    if (separate_v)
    {
        const auto base_v = rows.size();
        v_end = reflow_visible_segment(width, height, visible_rows, v_group_start, tail_start, fill_style, rows,
                                       cursor_found, cursor_row, cursor_column);
        v_segment_rows = rows.size() - base_v;
    }
    prepend_visible_h_history(rows, v_group_start, v_end, tail_start, separate_v, v_segment_rows, cursor_found,
                              cursor_row, marker_found, marker_row);
    finish_visible_history_reflow(width, height, visible_rows, v_in_history, separate_v, v_group_start, v_end,
                                  tail_start, marker_found, marker_row, cursor_found, cursor_row, cursor_column,
                                  map_cursor, old_width, size, fill_style, reset_alternate, rows);
}
inline void screen_buffer::resize(interop::cell_extent size, cell_style fill_style)
{
    if (alternate_active_)
    {
        resize_alternate_page(size, fill_style);
        return;
    }

    const auto old_history_size = history_.size();
    const auto old_lock_top = history_lock_top_;
    reflow_all_rows(size, fill_style, true, true, false);
    history_lock_top_ = history_.size() == old_history_size ? old_lock_top : 0;
}

inline void screen_buffer::resize_with_visible_history(interop::cell_extent size, cell_style fill_style,
                                                       interop::row_window visible)
{
    if (alternate_active_)
    {
        resize_alternate_page(size, fill_style);
        return;
    }

    if (size.columns == main_.width())
    {
        const auto old_history_rows = history_.size();
        const auto old_lock_top = history_lock_top_;
        reflow_all_rows(size, fill_style, true, true, false);
        history_lock_top_ = history_.size() == old_history_rows ? old_lock_top : 0;
        return;
    }
    reflow_visible_history(size, fill_style, visible, true, true);
}

inline void screen_buffer::set_history_lock_top(history_view_top value) noexcept
{
    assert(value == 0 || (value > 0 && static_cast<std::size_t>(value - 1) <= history_.size()));
    history_lock_top_ = value;
}

inline bool screen_buffer::history_row_stale(std::size_t index) const noexcept
{
    assert(index < history_.size());
    return history_[index].cells.size() != history_layout_width();
}

inline bool screen_buffer::history_has_stale_rows() const noexcept
{
    return history_stale_;
}

inline interop::column_count screen_buffer::history_layout_width() const noexcept
{
    return main_.width();
}

inline void screen_buffer::ensure_history_layout()
{
    if (!history_has_stale_rows())
    {
        return;
    }
    if (alternate_active_)
    {
        const auto visible_width = width_;
        const auto visible_height = height_;
        const auto visible_cursor = cursor_;
        const auto visible_view = view_;
        reflow_all_rows(interop::cell_extent{main_.width(), main_.height()}, history_reflow_fill_style_, false, false,
                        true);
        width_ = visible_width;
        height_ = visible_height;
        cursor_ = visible_cursor;
        view_ = visible_view;
    }
    else
    {
        reflow_all_rows(buffer_size(), history_reflow_fill_style_, false, true, true);
    }
}

inline void screen_buffer::resize_alternate_page(interop::cell_extent size, cell_style fill_style)
{
    const auto old_height = static_cast<std::size_t>(alternate_.height());
    const auto new_height = static_cast<std::size_t>(size.rows);
    assert(size.columns != 0 && size.rows != 0);
    const auto row_shift = static_cast<std::ptrdiff_t>(new_height) - static_cast<std::ptrdiff_t>(old_height);
    alternate_.resize_preserve_bottom(size, fill_style);
    cursor_.x = std::clamp<std::int32_t>(cursor_.x, 0, static_cast<std::int32_t>(size.columns) - 1);
    cursor_.y = std::clamp<std::int32_t>(cursor_.y + static_cast<std::int32_t>(row_shift), 0,
                                         static_cast<std::int32_t>(new_height) - 1);
    width_ = size.columns;
    height_ = size.rows;
    pending_main_fill_style_ = fill_style;
    spare_rows_.clear();
}

inline void screen_buffer::apply_pending_main_resize()
{
    const auto target = buffer_size();
    if (target.columns == main_.width() && target.rows == main_.height())
    {
        return;
    }
    const auto fill_style = pending_main_fill_style_;
    if (target.columns == main_.width())
    {
        reflow_all_rows(target, fill_style, false, false, false);
        return;
    }
    reflow_visible_history(target, fill_style,
                           interop::row_window{interop::to_virtual_row_index(history_.size()),
                                               interop::to_virtual_row_count(main_.height())},
                           false, false);
}

inline void screen_buffer::set_alternate(bool enabled)
{
    set_alternate(enabled, true);
}

inline void screen_buffer::set_alternate(bool enabled, bool clear)
{
    if (enabled)
    {
        if (!alternate_active_)
        {
            if (clear)
            {
                alternate_.clear(default_cell_style);
            }
            alternate_.mark_all_dirty();
            alternate_active_ = true;
        }
        return;
    }

    if (!alternate_active_)
    {
        return;
    }

    if (clear)
    {
        alternate_.clear(default_cell_style);
    }
    alternate_active_ = false;
    history_lock_top_ = 0;
    apply_pending_main_resize();
    history_lock_top_ = 0;
    main_.mark_all_dirty();
}

inline void screen_buffer::clear_history()
{
    history_trimmed_total_ += history_.size();
    history_.clear();
    history_lock_top_ = 0;
    history_stale_ = false;
    ++history_layout_generation_;
    ++history_reflow_generation_;
}

inline std::span<const cell> screen_buffer::history_line(std::size_t index) const
{
    if (index >= history_.size())
    {
        return {};
    }
    assert(history_[index].cells.size() == history_layout_width());
    return std::span<const cell>{history_[index].cells};
}

inline row_block screen_buffer::copy_history_row(std::size_t index) const
{
    if (index >= history_.size())
    {
        return {};
    }
    assert(history_[index].cells.size() == history_layout_width());
    return history_[index];
}

inline history_row_revision_value screen_buffer::history_row_revision(std::size_t index) const noexcept
{
    assert(index < history_.size());
    return history_[index].revision;
}

inline void screen_buffer::append_history(row_block row)
{
    assert(!line_flag_ops::has(row.state.flags, line_flag::dirty));
    assert(row.cells.size() == history_layout_width());
    history_.push_back(std::move(row));
    ++history_appended_total_;
    trim_history();
}

inline line_flags screen_buffer::history_flags(std::size_t index) const noexcept
{
    if (index >= history_.size())
    {
        return 0;
    }
    assert(history_[index].cells.size() == history_layout_width());
    return history_[index].state.flags;
}

inline std::optional<std::int32_t> screen_buffer::history_command_exit_code(std::size_t index) const noexcept
{
    if (index >= history_.size())
    {
        return std::nullopt;
    }
    assert(history_[index].cells.size() == history_layout_width());
    return history_[index].state.command_exit_code == no_command_exit_code
               ? std::nullopt
               : std::optional<std::int32_t>{history_[index].state.command_exit_code};
}

inline void screen_buffer::stamp_history_row(row_block &row) noexcept
{
    row.revision = ++history_row_revision_;
}

inline void screen_buffer::normalize_history_lock_after_trim() noexcept
{
    if (history_.empty())
    {
        history_lock_top_ = 0;
        history_stale_ = false;
        return;
    }
    if (history_lock_top_ > history_.size())
    {
        history_lock_top_ = interop::to_history_row_count(history_.size());
    }
}

inline void screen_buffer::trim_history()
{
    bool trimmed = false;
    auto history_size = history_.size();
    while (history_size > history_limit_)
    {
        auto &front = history_.front();
        if (!front.cells.empty())
        {
            spare_rows_.push_back(std::move(front.cells));
        }
        history_.pop_front();
        --history_size;
        ++history_trimmed_total_;
        trimmed = true;
    }
    if (trimmed)
    {
        normalize_history_lock_after_trim();
        ++history_layout_generation_;
    }
}

inline grapheme_store &screen_buffer::history_graphemes(std::size_t index) noexcept
{
    assert(index < history_.size());
    assert(history_[index].cells.size() == history_layout_width());
    return history_[index].graphemes;
}

inline const grapheme_store &screen_buffer::history_graphemes(std::size_t index) const noexcept
{
    assert(index < history_.size());
    assert(history_[index].cells.size() == history_layout_width());
    return history_[index].graphemes;
}

inline std::span<const char16_t> screen_buffer::cluster_of(std::size_t y, const cell &value) const noexcept
{
    if (!value.has_cluster())
    {
        return {};
    }
    return active_page().graphemes(y).view(grapheme_store::ref{value.offset(), value.length()});
}

inline std::span<const char16_t> screen_buffer::history_cluster_of(std::size_t index, const cell &value) const noexcept
{
    if (!value.has_cluster() || index >= history_.size())
    {
        return {};
    }
    assert(history_[index].cells.size() == history_layout_width());
    return history_[index].graphemes.view(grapheme_store::ref{value.offset(), value.length()});
}

// 把一行的 cluster 原地紧凑排列，丢弃编辑过程中遗留的不可达片段。
// 单行上限是 width_ * max_cluster_length（32767 * 255 ≈ 8.4M），store 容量
// 是 16M 单元，因此整理后必然装得下该行所有 cluster。
inline void screen_buffer::compact_row_graphemes(std::size_t y)
{
    auto &page = active_page();
    page.graphemes(y).compact(page.row_cells(y));
}

inline bool screen_buffer::row_damaged(std::size_t y) const noexcept
{
    return active_page().full_damage() || line_flag_ops::has(active_page().row(y).flags, line_flag::dirty);
}

inline void screen_buffer::clear_damage() noexcept
{
    active_page().clear_damage();
    pending_scroll_up_ = 0;
}

inline page &screen_buffer::active_page() noexcept
{
    if (alternate_active_)
    {
        return alternate_;
    }
    return main_;
}

inline const page &screen_buffer::active_page() const noexcept
{
    if (alternate_active_)
    {
        return alternate_;
    }
    return main_;
}

} // namespace corehost::screen

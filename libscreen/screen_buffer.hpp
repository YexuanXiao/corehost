#pragma once

#include "cell.hpp"
#include "libinterop/cell_geometry.hpp"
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

    // Row-owned text view for the cell at x: cluster cells resolve through the
    // row grapheme store; scalar/blank cells expose the stored UTF-16 unit.
    [[nodiscard]] std::u16string_view text_of(std::size_t x) const noexcept
    {
        assert(x < cells.size());
        const auto &value = cells[x];
        if (value.has_cluster())
        {
            const auto cluster = graphemes.view(grapheme_store::ref{value.offset(), value.length()});
            return {cluster.data(), cluster.size()};
        }
        return {&value.primary_, 1};
    }
};

static_assert(sizeof(row_state) == 8);

[[nodiscard]] inline char16_t row_primary_char(const row_block &row, std::size_t x) noexcept
{
    return x < row.cells.size() ? row.cells[x].primary() : char16_t{};
}

// Page rows are independently owned row blocks in a bizwen::deque. This keeps
// a row contiguous for span/CHAR_INFO projection while allowing O(1) row moves
// into history without copying 16B cells.
class page
{
  public:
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
        for (auto &row : rows_)
        {
            row.cells.assign(width_, cell::blank(fill_style));
            row.state = {};
            row.graphemes.clear();
        }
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
        row_block row{cell_vector(width_, cell::blank(fill_style)), row_state{}, {}};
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
    void mark_used(std::size_t y, std::size_t end) noexcept;
    void clear_damage() noexcept;
    void mark_all_dirty() noexcept;

  private:
    interop::column_count width_{};
    interop::row_count height_{};
    bool damage_active_{};
    bool full_damage_{};
    std::uint64_t revision_{};
    bizwen::deque<row_block> rows_;
};

// resize 的中间产物：逻辑行折行所需的源行视图，以及折行后的结果。
struct reflow_source
{
    std::span<const cell> cells;
    const grapheme_store *graphemes{};
    line_flags flags{};
    std::int32_t command_exit_code{no_command_exit_code};
    std::size_t used_columns{};
};

struct reflow_result
{
    std::vector<row_block> rows;
    bool cursor_found{};
    std::size_t cursor_row{};
    std::size_t cursor_column{};
};

// 逻辑行末尾的空白不参与折行：返回内容结束位置（行号 + 行内列）。
// 光标所在格即便为空白也要保留，否则折行后光标会丢失。
struct reflow_limit
{
    std::size_t row{};
    std::size_t column{};

    friend constexpr bool operator==(const reflow_limit &, const reflow_limit &) noexcept = default;
};

[[nodiscard]] inline reflow_limit trailing_content_end(std::span<const reflow_source> sources, std::size_t start,
                                                       std::size_t end, bool cursor_line, std::size_t cursor_row,
                                                       std::size_t cursor_column) noexcept
{
    for (std::size_t row = end; row-- > start;)
    {
        const auto &cells = sources[row].cells;
        for (std::size_t x = cells.size(); x-- > 0;)
        {
            const auto &value = cells[x];
            if (cursor_line && row == cursor_row && x == cursor_column)
            {
                return {row, x + 1};
            }
            if (value.is_continuation())
            {
                continue;
            }
            if (value.primary() == u' ' || value.primary() == u'\u3000')
            {
                continue;
            }
            return {row, x + 1};
        }
        // 整行为空白：继续向前一行找内容。
    }
    return {start, 0};
}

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
    void write_cell(std::size_t x, std::size_t y, cell value);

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

    [[nodiscard]] std::uint64_t history_appended_total() const noexcept
    {
        return history_appended_total_;
    }

    [[nodiscard]] std::uint64_t history_trimmed_total() const noexcept
    {
        return history_trimmed_total_;
    }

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
    void clear_wide_neighborhood(page &target, std::size_t x, std::size_t y);
    void repair_wide_pairs(std::size_t y);
    [[nodiscard]] cell_style style_for_legacy(std::uint16_t attributes);
    void trim_history();

    [[nodiscard]] std::vector<reflow_source> collect_reflow_sources() const;
    void reflow_into(std::span<const reflow_source> sources, std::size_t width, cell_style fill_style,
                     std::size_t cursor_source_row, std::size_t cursor_source_column, reflow_result &result);

    interop::column_count width_{};
    interop::row_count height_{};
    coord cursor_;
    coord saved_cursor_;
    coord alternate_saved_cursor_;
    bool saved_cursor_valid_{};
    bool alternate_saved_cursor_valid_{};
    std::size_t history_limit_{};
    std::uint64_t history_appended_total_{};
    std::uint64_t history_trimmed_total_{};
    std::size_t pending_scroll_up_{};
    page main_;
    viewport view_;
    // Win32 multiple screen buffers are not modeled here. This is only the VT
    // alternate screen; its storage is cleared on every leave and re-entry.
    page alternate_;
    bool alternate_active_{};
    bizwen::deque<row_block> history_;
    std::vector<cell_vector> spare_rows_;
    cell_vector blank_template_;
    cell_style blank_style_{default_cell_style};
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
        rows_.push_back(row_block{cell_vector(width_, cell::blank(fill_style)), row_state{}, {}});
    }
    mark_all_dirty();
}

inline void page::mark_dirty(std::size_t y) noexcept
{
    assert(y < rows_.size());
    rows_[y].revision = ++revision_;
    if (full_damage_)
    {
        return;
    }
    rows_[y].state.flags |= line_flag_ops::raw(line_flag::dirty);
    damage_active_ = true;
}

inline void page::mark_used(std::size_t y, std::size_t end) noexcept
{
    assert(y < rows_.size());
    assert(end <= width_);
    assert(end <= std::numeric_limits<std::uint16_t>::max());
    rows_[y].state.used_columns = std::max<std::uint16_t>(rows_[y].state.used_columns, static_cast<std::uint16_t>(end));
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
    auto &target = active_page().row(y);
    target.flags = line_flag_ops::combine(target.flags, line_flag_ops::raw(value));
    active_page().mark_dirty(y);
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

inline void screen_buffer::clear_wide_neighborhood(page &target, std::size_t x, std::size_t y)
{
    assert(x < width_);
    assert(y < height_);
    const auto old = target.at(x, y);
    if (old.is_continuation())
    {
        if (x == 0)
        {
            // A tail without a head is malformed input, not a valid pair.
            target.at(x, y) = cell::blank(old.style(), old.hyperlink());
            target.mark_dirty(y);
            return;
        }
        assert(target.at(x - 1, y).is_wide());
        const auto &head = target.at(x - 1, y);
        target.at(x - 1, y) = cell::blank(head.style(), head.hyperlink());
        target.mark_dirty(y);
    }
    else if (old.is_wide())
    {
        if (x + 1 >= width_)
        {
            // A wide head at the last column is malformed; clear it rather than
            // writing past the row.
            target.at(x, y) = cell::blank(old.style(), old.hyperlink());
            target.mark_dirty(y);
            return;
        }
        assert(target.at(x + 1, y).is_continuation());
        auto &tail = target.at(x + 1, y);
        tail = cell::blank(old.style(), old.hyperlink());
        target.mark_dirty(y);
    }
}

inline void screen_buffer::write_cell(std::size_t x, std::size_t y, cell value)
{
    assert(x < width_);
    assert(y < height_);
    const bool wide = value.is_wide();
    assert(!wide || x + 1 < width_);

    auto &target = active_page();
    // Re-writing an existing pair's tail must not clear its head first.
    if (!(value.is_continuation() && target.at(x, y).is_continuation()))
    {
        clear_wide_neighborhood(target, x, y);
    }
    if (wide)
    {
        assert(x + 1 < width_);
        if (x + 1 < width_)
        {
            clear_wide_neighborhood(target, x + 1, y);
        }
    }

    // A single write reports damage and used columns once for the whole
    // cluster; the helpers below tolerate the wide tail sharing the row.
    target.at(x, y) = value;
    if (wide)
    {
        target.at(x + 1, y) = cell::tail(value.style(), value.hyperlink(), value.flags());
    }
    target.mark_dirty(y);
    target.mark_used(y, x + (wide ? 2 : 1));
}

inline void screen_buffer::repair_wide_pairs(std::size_t y)
{
    assert(y < height_);
    auto &target = active_page();
    auto row = target.row_cells(y);
    for (std::size_t x = 0; x < width_; ++x)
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
        ++x; // valid head/tail pair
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
    const auto start = x;
    const auto prototype = cell::scalar(u'\0', style, cell_width::narrow, hyperlink, flags);
    auto &target = active_page();
    auto cells = target.row_cells(y);

    bool all_narrow = true;
    for (std::size_t i = 0; i < count; ++i)
    {
        if (cells[x + i].width_ != cell_width::narrow)
        {
            all_narrow = false;
            break;
        }
    }
    if (all_narrow)
    {
        auto value = prototype;
        for (std::size_t i = 0; i < count; ++i)
        {
            value.primary_ = text[i];
            cells[x + i] = value;
        }
        x += count;
        target.mark_dirty(y);
        target.mark_used(y, x);
        return count;
    }

    for (std::size_t i = 0; i < count; ++i)
    {
        const auto old = cells[x];
        if (old.width_ != cell_width::narrow)
        {
            if (old.is_continuation() && x > 0)
            {
                const auto &head = cells[x - 1];
                cells[x - 1] = cell::blank(head.style(), head.hyperlink());
                target.mark_dirty(y);
            }
            else if (old.is_wide() && x + 1 < width_ && cells[x + 1].is_continuation())
            {
                cells[x + 1] = cell::blank(old.style(), old.hyperlink());
                target.mark_dirty(y);
            }
        }
        auto value = prototype;
        value.primary_ = text[i];
        cells[x] = value;
        ++x;
    }
    target.mark_dirty(y);
    target.mark_used(y, x);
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
            write_cell(x + index, y, cell::scalar(text[index], style, cell_width::narrow, hyperlink, flags));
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
        result.push_back(value.primary());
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
    return value.primary();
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
    for (std::size_t x = 0; x < width_; ++x)
    {
        const auto &value = at(x, y);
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
            result.push_back(value.primary());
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
            result.push_back(value.primary());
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
        result.push_back(value.primary());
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
    const auto x_begin = std::max<std::int32_t>(area.x, 0);
    const auto y_begin = std::max<std::int32_t>(area.y, 0);
    const auto x_end = std::min<std::size_t>(width_, static_cast<std::size_t>(area.x) + area.width);
    const auto y_end = std::min<std::size_t>(height_, static_cast<std::size_t>(area.y) + area.height);
    if (x_begin >= static_cast<std::int32_t>(x_end) || y_begin >= static_cast<std::int32_t>(y_end))
    {
        return;
    }

    auto &target = active_page();
    for (auto y = y_begin; y < static_cast<std::int32_t>(y_end); ++y)
    {
        for (auto x = x_begin; x < static_cast<std::int32_t>(x_end); ++x)
        {
            target.at(x, y) = value;
        }
        if (value.is_wide() || value.is_continuation())
        {
            repair_wide_pairs(static_cast<std::size_t>(y));
        }
        target.mark_dirty(static_cast<std::size_t>(y));
        target.mark_used(static_cast<std::size_t>(y), x_end);
    }
}

inline void screen_buffer::fill_rect_unprotected(interop::cell_rect area, cell value)
{
    const auto x_begin = std::max<std::int32_t>(area.x, 0);
    const auto y_begin = std::max<std::int32_t>(area.y, 0);
    const auto x_end = std::min<std::size_t>(width_, static_cast<std::size_t>(area.x) + area.width);
    const auto y_end = std::min<std::size_t>(height_, static_cast<std::size_t>(area.y) + area.height);
    if (x_begin >= static_cast<std::int32_t>(x_end) || y_begin >= static_cast<std::int32_t>(y_end))
    {
        return;
    }

    for (auto y = y_begin; y < static_cast<std::int32_t>(y_end); ++y)
    {
        for (auto x = x_begin; x < static_cast<std::int32_t>(x_end); ++x)
        {
            if (cell_flags_ops::is_protected(at(static_cast<std::size_t>(x), static_cast<std::size_t>(y)).flags()))
            {
                continue;
            }
            write_cell(static_cast<std::size_t>(x), static_cast<std::size_t>(y), value);
        }
    }
}

inline void screen_buffer::clear(cell_style style)
{
    fill_rect(interop::make_cell_rect(0, 0, width_, height_), cell::blank(style));
}

inline std::size_t screen_buffer::read_char_info(interop::cell_rect area, std::span<char_info> out) const noexcept
{
    const auto x_end = std::min<std::int32_t>(static_cast<std::int32_t>(area.x) + area.width, width_);
    const auto y_end = std::min<std::int32_t>(static_cast<std::int32_t>(area.y) + area.height, height_);

    const auto out_size = out.size();
    std::size_t count = 0;
    for (auto y = static_cast<std::int32_t>(area.y); y < y_end && count < out_size; ++y)
    {
        for (auto x = static_cast<std::int32_t>(area.x); x < x_end && count < out_size; ++x)
        {
            out[count++] = char_info_at(coord{x, y});
        }
    }
    return count;
}

inline std::size_t screen_buffer::write_char_info(interop::cell_rect area, std::span<const char_info> values) noexcept
{
    const auto x_end = static_cast<std::int32_t>(area.x) + area.width;
    const auto y_end = static_cast<std::int32_t>(area.y) + area.height;
    const auto values_size = values.size();
    std::size_t index = 0;
    for (auto y = static_cast<std::int32_t>(area.y); y < y_end && index < values_size; ++y)
    {
        for (auto x = static_cast<std::int32_t>(area.x); x < x_end && index < values_size; ++x)
        {
            if (x < 0 || y < 0 || static_cast<std::size_t>(x) >= width_ || static_cast<std::size_t>(y) >= height_)
            {
                ++index;
                continue;
            }

            auto value = values[index++];
            const auto is_tail = (value.attributes & interop::win32::lvb_trailing_byte) != 0;
            const auto is_head = (value.attributes & interop::win32::lvb_leading_byte) != 0;
            value.attributes = static_cast<std::uint16_t>(
                value.attributes & ~(interop::win32::lvb_leading_byte | interop::win32::lvb_trailing_byte));
            const auto style = style_for_legacy(value.attributes);

            if (is_tail)
            {
                write_cell(static_cast<std::size_t>(x), static_cast<std::size_t>(y), cell::tail(style));
                continue;
            }

            const auto next_is_tail = x + 1 < x_end && index < values.size() &&
                                      (values[index].attributes & interop::win32::lvb_trailing_byte) != 0;
            const auto wide = (is_head || next_is_tail) && static_cast<std::size_t>(x) + 1 < width_;
            write_cell(static_cast<std::size_t>(x), static_cast<std::size_t>(y),
                       cell::scalar(value.character, style, wide ? cell_width::wide : cell_width::narrow));
            if (wide)
            {
                if (next_is_tail)
                {
                    ++index;
                }
                ++x;
            }
        }
    }
    return index;
}

inline std::size_t screen_buffer::read_char_info_abi(interop::cell_rect area,
                                                     std::span<interop::win32::char_info> out) const noexcept
{
    const auto x_end = std::min<std::int32_t>(static_cast<std::int32_t>(area.x) + area.width, width_);
    const auto y_end = std::min<std::int32_t>(static_cast<std::int32_t>(area.y) + area.height, height_);

    const auto out_size = out.size();
    std::size_t count = 0;
    for (auto y = static_cast<std::int32_t>(area.y); y < y_end && count < out_size; ++y)
    {
        for (auto x = static_cast<std::int32_t>(area.x); x < x_end && count < out_size; ++x)
        {
            out[count++] = to_win32(char_info_at(coord{x, y}));
        }
    }
    return count;
}

inline std::size_t screen_buffer::write_char_info_abi(interop::cell_rect area,
                                                      std::span<const interop::win32::char_info> values) noexcept
{
    const auto x_end = static_cast<std::int32_t>(area.x) + area.width;
    const auto y_end = static_cast<std::int32_t>(area.y) + area.height;
    const auto values_size = values.size();
    std::size_t index = 0;
    for (auto y = static_cast<std::int32_t>(area.y); y < y_end && index < values_size; ++y)
    {
        for (auto x = static_cast<std::int32_t>(area.x); x < x_end && index < values_size; ++x)
        {
            if (x < 0 || y < 0 || static_cast<std::size_t>(x) >= width_ || static_cast<std::size_t>(y) >= height_)
            {
                ++index;
                continue;
            }

            auto value = from_win32(values[index++]);
            const auto is_tail = (value.attributes & interop::win32::lvb_trailing_byte) != 0;
            const auto is_head = (value.attributes & interop::win32::lvb_leading_byte) != 0;
            value.attributes = static_cast<std::uint16_t>(
                value.attributes & ~(interop::win32::lvb_leading_byte | interop::win32::lvb_trailing_byte));
            const auto style = style_for_legacy(value.attributes);

            if (is_tail)
            {
                write_cell(static_cast<std::size_t>(x), static_cast<std::size_t>(y), cell::tail(style));
                continue;
            }

            const auto next_is_tail = x + 1 < x_end && index < values.size() &&
                                      (values[index].attributes & interop::win32::lvb_trailing_byte) != 0;
            const auto wide = (is_head || next_is_tail) && static_cast<std::size_t>(x) + 1 < width_;
            write_cell(static_cast<std::size_t>(x), static_cast<std::size_t>(y),
                       cell::scalar(value.character, style, wide ? cell_width::wide : cell_width::narrow));
            if (wide)
            {
                if (next_is_tail)
                {
                    ++index;
                }
                ++x;
            }
        }
    }
    return index;
}

inline std::size_t screen_buffer::read_chars(coord start, std::span<char16_t> out) const noexcept
{
    if (start.x < 0 || start.y < 0 || static_cast<std::size_t>(start.x) >= width_ ||
        static_cast<std::size_t>(start.y) >= height_)
    {
        return 0;
    }

    std::size_t count = 0;
    for (auto y = start.y; y < height_ && count < out.size(); ++y)
    {
        for (auto x = y == start.y ? start.x : 0; x < width_ && count < out.size(); ++x)
        {
            const auto &value = at(static_cast<std::size_t>(x), static_cast<std::size_t>(y));
            // 续接单元与图片单元没有可显示字符；其余（含 cluster，其 primary 为 U+FFFD）直接取 primary。
            out[count++] = value.is_continuation() || value.has_image() ? u' ' : value.primary();
        }
    }
    return count;
}
inline std::size_t screen_buffer::read_attrs(coord start, std::span<std::uint16_t> out) const noexcept
{
    auto x = start.x;
    auto y = start.y;
    if (x < 0 || y < 0 || static_cast<std::size_t>(x) >= width_ || static_cast<std::size_t>(y) >= height_)
    {
        return 0;
    }

    const auto out_size = out.size();
    std::size_t count = 0;
    while (count < out_size && static_cast<std::size_t>(y) < height_)
    {
        out[count++] = char_info_at(coord{x, y}).attributes;
        if (++x >= width_)
        {
            x = 0;
            ++y;
        }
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
    const auto x_end = std::min<std::int32_t>(static_cast<std::int32_t>(area.x) + area.width, width_);
    const auto y_end = std::min<std::int32_t>(static_cast<std::int32_t>(area.y) + area.height, height_);

    for (auto y = static_cast<std::int32_t>(area.y); y < y_end; ++y)
    {
        for (auto x = static_cast<std::int32_t>(area.x); x < x_end; ++x)
        {
            const auto &old = at(static_cast<std::size_t>(x), static_cast<std::size_t>(y));
            write_cell(static_cast<std::size_t>(x), static_cast<std::size_t>(y),
                       cell::scalar(character, old.style(), cell_width::narrow, old.hyperlink(), old.flags()));
        }
    }
}

inline void screen_buffer::fill_attrs(interop::cell_rect area, std::uint16_t attributes) noexcept
{
    const auto x_end = std::min<std::int32_t>(static_cast<std::int32_t>(area.x) + area.width, width_);
    const auto y_end = std::min<std::int32_t>(static_cast<std::int32_t>(area.y) + area.height, height_);
    const auto style = style_for_legacy(attributes);
    auto &target = active_page();
    for (auto y = static_cast<std::int32_t>(area.y); y < y_end; ++y)
    {
        for (auto x = static_cast<std::int32_t>(area.x); x < x_end; ++x)
        {
            target.at(static_cast<std::size_t>(x), static_cast<std::size_t>(y)) =
                target.at(static_cast<std::size_t>(x), static_cast<std::size_t>(y)).with_style(style);
            target.mark_dirty(static_cast<std::size_t>(y));
        }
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
            if (!write_glyph(cursor_, cluster_text, columns, style, hyperlink))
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
    if (glyph.size() == 1)
    {
        // write_glyph 已断言过位置和 wide 的尾部空间，单码点路径不必再走
        // write_scalar 的公开边界检查。
        if (width == cell_width::wide)
        {
            return write_wide_scalar(static_cast<std::size_t>(position.x), static_cast<std::size_t>(position.y),
                                     glyph[0], style, hyperlink, flags);
        }
        write_cell(static_cast<std::size_t>(position.x), static_cast<std::size_t>(position.y),
                   cell::scalar(glyph[0], style, cell_width::narrow, hyperlink, flags));
        return true;
    }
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
        auto source_row = row_cells(static_cast<std::size_t>(source_y));
        auto dest_row = row_cells(static_cast<std::size_t>(dest_y));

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

        repair_wide_pairs(static_cast<std::size_t>(dest_y));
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
        auto &front = target.block(0);
        if (!alternate_active_ && history_limit_ != 0)
        {
            assert(front.state.used_columns <= std::numeric_limits<std::uint16_t>::max());
            history_.push_back(row_block{
                std::move(front.cells),
                row_state{line_flag_ops::without(front.state.flags, line_flag::dirty),
                          static_cast<std::uint16_t>(front.state.used_columns), front.state.command_exit_code},
                std::move(front.graphemes),
            });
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
            if (blank_template_.size() != width_ || blank_style_ != fill_style)
            {
                blank_template_.assign(width_, cell::blank(fill_style));
                blank_style_ = fill_style;
            }
            std::copy(blank_template_.begin(), blank_template_.end(), row.begin());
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
        for (auto y = bottom - lines; y-- > top;)
        {
            auto &source = target.block(y);
            auto &destination = target.block(y + lines);
            destination.cells = std::move(source.cells);
            destination.graphemes = std::move(source.graphemes);
            destination.state = source.state;
        }
        for (auto y = top; y < top + lines; ++y)
        {
            target.block(y).cells.assign(width_, cell::blank(fill_style));
            target.block(y).state = {};
            target.graphemes(y) = {};
        }
    }
    else
    {
        copy_rect(interop::make_cell_rect(area.x, top, area.width, bottom - top - lines), interop::cell_rect{}, false,
                  coord{static_cast<std::int32_t>(area.x), static_cast<std::int32_t>(top + lines)});
        fill_rect(interop::make_cell_rect(area.x, top, area.width, lines), cell::blank(fill_style));
    }

    for (auto y = top; y < bottom; ++y)
    {
        target.mark_dirty(y);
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
        for (auto y = area.y; y + lines < y_end; ++y)
        {
            auto &source = target.block(y + lines);
            auto &destination = target.block(y);
            destination.cells = std::move(source.cells);
            destination.graphemes = std::move(source.graphemes);
            destination.state = source.state;
        }
        for (auto y = y_end - lines; y < y_end; ++y)
        {
            target.block(y).cells.assign(width_, cell::blank(fill_style));
            target.block(y).state = {};
            target.graphemes(y) = {};
        }
    }
    else
    {
        for (auto y = area.y; y + lines < y_end; ++y)
        {
            auto &source_store = target.graphemes(y + lines);
            auto &dest_store = target.graphemes(y);
            for (auto x = area.x; x < x_end; ++x)
            {
                auto value = target.at(x, y + lines);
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
                target.at(x, y) = value;
            }
        }
        for (auto y = y_end - lines; y < y_end; ++y)
        {
            for (auto x = area.x; x < x_end; ++x)
            {
                target.at(x, y) = cell::blank(fill_style);
            }
        }
    }

    for (std::size_t y = area.y; y < y_end; ++y)
    {
        target.mark_dirty(y);
        target.mark_used(y, x_end);
    }
}

inline std::vector<reflow_source> screen_buffer::collect_reflow_sources() const
{
    std::vector<reflow_source> sources;
    sources.reserve(history_.size() + height_);
    for (const auto &entry : history_)
    {
        sources.push_back(reflow_source{entry.cells, &entry.graphemes, entry.state.flags, entry.state.command_exit_code,
                                        entry.state.used_columns});
    }
    for (std::size_t y = 0; y < height_; ++y)
    {
        sources.push_back(reflow_source{main_.row_cells(y), &main_.graphemes(y), main_.row(y).flags,
                                        main_.row(y).command_exit_code, main_.row(y).used_columns});
    }
    return sources;
}

inline void screen_buffer::reflow_into(std::span<const reflow_source> sources, std::size_t width, cell_style fill_style,
                                       std::size_t cursor_source_row, std::size_t cursor_source_column,
                                       reflow_result &result)
{
    result.rows.clear();
    result.rows.reserve(sources.size() + 1);
    result.cursor_found = false;

    const bool has_cursor = cursor_source_row < sources.size();
    const auto last_content =
        trailing_content_end(sources, 0, sources.size(), has_cursor, cursor_source_row, cursor_source_column);

    for (std::size_t start = 0; start < sources.size();)
    {
        if (start > last_content.row)
        {
            break;
        }
        auto end = start + 1;
        while (end < sources.size() && (line_flag_ops::has(sources[end].flags, line_flag::wrapped) ||
                                        line_flag_ops::has(sources[end - 1].flags, line_flag::wrap)))
        {
            ++end;
        }

        const bool cursor_line = cursor_source_row >= start && cursor_source_row < end;
        // 逻辑行末尾的空白不参与折行，除非那里是光标所在格。
        const auto limit =
            trailing_content_end(sources, start, end, cursor_line, cursor_source_row, cursor_source_column);
        const auto base_flags =
            sources[start].flags & ~(line_flag_ops::raw(line_flag::wrap) | line_flag_ops::raw(line_flag::wrapped));
        const auto base_exit = sources[start].command_exit_code;
        auto target_x = std::size_t{};
        row_block current{cell_vector(width, cell::blank(fill_style)), row_state{}, {}};
        current.state.flags = base_flags;
        current.state.command_exit_code = base_exit;

        for (auto row_index = start; row_index < end; ++row_index)
        {
            const auto &source = sources[row_index];
            // limit 之后的行整行都是尾部空白，不产出；limit 所在行截断到内容末尾。
            if (row_index > limit.row)
            {
                break;
            }
            const auto stop = row_index < limit.row ? std::min<std::size_t>(source.used_columns, source.cells.size())
                                                    : std::min<std::size_t>(limit.column, source.cells.size());
            for (std::size_t x = 0; x < stop; ++x)
            {
                if (source.cells[x].is_continuation())
                {
                    continue;
                }

                auto value = source.cells[x];
                auto columns = value.is_wide() ? std::size_t{2} : std::size_t{1};

                if (target_x + columns > width)
                {
                    if (target_x == 0)
                    {
                        value = cell::blank(value.style(), value.hyperlink());
                        columns = 1;
                    }
                    else
                    {
                        current.state.used_columns = static_cast<std::uint16_t>(target_x);
                        current.state.flags |= line_flag_ops::raw(line_flag::dirty);
                        current.state.flags |= line_flag_ops::raw(line_flag::wrap);
                        result.rows.push_back(std::move(current));

                        current = row_block{cell_vector(width, cell::blank(fill_style)), row_state{}, {}};
                        current.state.flags = base_flags | line_flag_ops::raw(line_flag::wrapped);
                        current.state.command_exit_code = base_exit;
                        target_x = 0;
                    }
                }

                if (value.has_cluster())
                {
                    const auto cluster = source.graphemes->view(grapheme_store::ref{value.offset(), value.length()});
                    if (current.graphemes.can_append(cluster.size()))
                    {
                        const auto ref = current.graphemes.append(cluster);
                        value = value.with_cluster_ref(ref.offset, ref.length);
                    }
                    else
                    {
                        value = cell::blank(value.style(), value.hyperlink());
                    }
                }

                current.cells[target_x] = value;
                if (columns == 2 && target_x + 1 < width)
                {
                    current.cells[target_x + 1] = cell::tail(value.style(), value.hyperlink(), value.flags());
                }

                if (cursor_line && row_index == cursor_source_row && x == cursor_source_column)
                {
                    result.cursor_row = result.rows.size();
                    result.cursor_column = target_x;
                    result.cursor_found = true;
                }

                target_x += columns;
            }
            if (!result.cursor_found && cursor_line && row_index == cursor_source_row)
            {
                // The cursor can sit just after the last cell (end of the
                // prompt). There is no cell at that offset, so record it at the
                // row's output end before the row is finalized or wrapped.
                result.cursor_row = result.rows.size();
                result.cursor_column = target_x;
                result.cursor_found = true;
            }
        }

        assert(target_x <= std::numeric_limits<std::uint16_t>::max());
        current.state.used_columns = static_cast<std::uint16_t>(target_x);
        current.state.flags |= line_flag_ops::raw(line_flag::dirty);
        // 纯尾部空白行不产出；位于最后内容之前的空行必须保留，否则 resize
        // 会把输出中的空行吃掉。至少要留一行，避免输出为空。
        if (target_x != 0 || result.rows.empty() || start <= last_content.row)
        {
            result.rows.push_back(std::move(current));
        }
        start = end;
    }
}

inline void screen_buffer::resize(interop::cell_extent size, cell_style fill_style)
{
    const auto width = static_cast<std::size_t>(size.columns);
    const auto height = static_cast<std::size_t>(size.rows);
    assert(width != 0 && height != 0);
    LOG2("screen resize begin old=%zux%zu new=%zux%zu history=%zu cursor=%d,%d", width_, height_, width, height,
         history_.size(), cursor_.x, cursor_.y);

    for (std::size_t index = 0; index < std::min<std::size_t>(history_.size(), 4); ++index)
    {
        const auto &row = history_[index];
        LOG2("screen resize before[%zu]=%04x%04x%04x%04x used=%u", index, row_primary_char(row, 0),
             row_primary_char(row, 1), row_primary_char(row, 2), row_primary_char(row, 3),
             static_cast<unsigned>(row.state.used_columns));
    }

    // Cached rows/template carry the old width. Keeping them across a resize
    // lets scroll_up copy a new-width blank template into an old-width row.
    spare_rows_.clear();
    blank_template_.clear();

    const auto source_y = static_cast<std::size_t>(std::clamp<std::int32_t>(cursor_.y, 0, height_ - 1));
    const auto cursor_source_row = history_.size() + source_y;
    auto cursor_source_column = static_cast<std::size_t>(std::clamp<std::int32_t>(cursor_.x, 0, width_ - 1));
    while (cursor_source_column > 0 && main_.row_cells(source_y)[cursor_source_column].is_continuation())
    {
        --cursor_source_column;
    }

    auto sources = collect_reflow_sources();
    reflow_result result;
    reflow_into(sources, width, fill_style, cursor_source_row, cursor_source_column, result);

    // 保留最后一行，滚动历史超限时从头丢弃。
    assert(!result.rows.empty());

    auto active_rows = std::min(height, result.rows.size());
    auto history_count = result.rows.size() - active_rows;
    if (history_count > history_limit_)
    {
        const auto drop = history_count - history_limit_;
        result.rows.erase(result.rows.begin(), result.rows.begin() + static_cast<std::ptrdiff_t>(drop));
        if (result.cursor_found)
        {
            result.cursor_row = result.cursor_row >= drop ? result.cursor_row - drop : 0;
        }
        history_count -= drop;
    }

    clear_history();
    for (std::size_t index = 0; index < history_count; ++index)
    {
        auto &entry = result.rows[index];
        assert(entry.state.used_columns <= std::numeric_limits<std::uint16_t>::max());
        history_.push_back(row_block{
            std::move(entry.cells),
            row_state{line_flag_ops::without(entry.state.flags, line_flag::dirty),
                      static_cast<std::uint16_t>(entry.state.used_columns), entry.state.command_exit_code},
            std::move(entry.graphemes),
        });
        ++history_appended_total_;
    }

    page resized_main(size, fill_style);
    for (std::size_t y = 0; y < height; ++y)
    {
        const auto index = history_count + y;
        if (index < result.rows.size())
        {
            resized_main.block(y) = std::move(result.rows[index]);
        }
    }
    resized_main.mark_all_dirty();

    alternate_ = page(size, fill_style);
    main_ = std::move(resized_main);
    width_ = size.columns;
    height_ = size.rows;
    (void)view_.clamp_to_buffer(buffer_size());

    if (result.cursor_found && result.cursor_row >= history_count)
    {
        cursor_ = coord{static_cast<std::int32_t>(std::min(result.cursor_column, width - 1)),
                        static_cast<std::int32_t>(std::min(result.cursor_row - history_count, height - 1))};
    }
    else
    {
        cursor_ = coord{std::clamp<std::int32_t>(cursor_.x, 0, static_cast<std::int32_t>(width) - 1),
                        std::clamp<std::int32_t>(cursor_.y, 0, static_cast<std::int32_t>(height) - 1)};
    }
    LOG2("screen resize end new=%zux%zu history=%zu result_rows=%zu cursor=%d,%d", width_, height_, history_.size(),
         result.rows.size(), cursor_.x, cursor_.y);
    if (!history_.empty() && height_ != 0)
    {
        const auto &history_last = history_.back();
        const auto &history_first = history_.front();
        const auto &active_first = main_.block(0);
        const auto &active_last = main_.block(height_ - 1);
        LOG2("screen resize rows history_first=%04x%04x history_last=%04x%04x active_first=%04x%04x "
             "active_last=%04x%04x",
             row_primary_char(history_first, 0), row_primary_char(history_first, 1), row_primary_char(history_last, 0),
             row_primary_char(history_last, 1), row_primary_char(active_first, 0), row_primary_char(active_first, 1),
             row_primary_char(active_last, 0), row_primary_char(active_last, 1));
        const auto history_probe = std::min<std::size_t>(history_.size(), 6);
        for (std::size_t index = 0; index < history_probe; ++index)
        {
            const auto &row = history_[index];
            LOG2("screen resize history[%zu]=%04x%04x%04x%04x used=%u", index, row_primary_char(row, 0),
                 row_primary_char(row, 1), row_primary_char(row, 2), row_primary_char(row, 3),
                 static_cast<unsigned>(row.state.used_columns));
        }
    }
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
    main_.mark_all_dirty();
}

inline void screen_buffer::clear_history()
{
    history_trimmed_total_ += history_.size();
    history_.clear();
}

inline std::span<const cell> screen_buffer::history_line(std::size_t index) const
{
    if (index >= history_.size())
    {
        return {};
    }
    return std::span<const cell>{history_[index].cells};
}

inline row_block screen_buffer::copy_history_row(std::size_t index) const
{
    if (index >= history_.size())
    {
        return {};
    }
    return history_[index];
}

inline void screen_buffer::append_history(row_block row)
{
    assert(!line_flag_ops::has(row.state.flags, line_flag::dirty));
    assert(row.cells.size() == width_);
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
    return history_[index].state.flags;
}

inline std::optional<std::int32_t> screen_buffer::history_command_exit_code(std::size_t index) const noexcept
{
    if (index >= history_.size())
    {
        return std::nullopt;
    }
    return history_[index].state.command_exit_code == no_command_exit_code
               ? std::nullopt
               : std::optional<std::int32_t>{history_[index].state.command_exit_code};
}

inline void screen_buffer::trim_history()
{
    while (history_.size() > history_limit_)
    {
        auto &front = history_.front();
        if (!front.cells.empty())
        {
            spare_rows_.push_back(std::move(front.cells));
        }
        history_.pop_front();
        ++history_trimmed_total_;
    }
}

inline grapheme_store &screen_buffer::history_graphemes(std::size_t index) noexcept
{
    assert(index < history_.size());
    return history_[index].graphemes;
}

inline const grapheme_store &screen_buffer::history_graphemes(std::size_t index) const noexcept
{
    assert(index < history_.size());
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

#pragma once

#include "libconfig/config.hpp"
#include "libinterop/text_geometry.hpp"
#include "libinterop/render_geometry.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_row_cache.hpp"
#include "renderer_text_style.hpp"

#include <cassert>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace corehost::window
{
// Owns the current row's complex text runs and the flat arenas backing them.
// The aggregator supplies the row and frame inputs; this state only updates
// its own arenas and exposes read-only spans to the painter.
class renderer_complex_run_state
{
  public:
    struct run
    {
        interop::column_count start{};
        interop::column_count end{};
        interop::text_offset text_offset{};
        interop::text_length text_length{};
        interop::element_count color_span_begin{};
        interop::element_count color_span_count{};
        interop::element_count color_region_begin{};
        interop::element_count color_region_count{};
        config::console_color foreground{};
        interop::render alpha{1.0f};
        uitext::font_style style{uitext::font_style::regular};
        bool blink_off{};
        bool color{};
    };

    void build(const config::corehost_config &config, const config::color_scheme &scheme,
               const renderer_row_cache &rows, renderer_glyph_cache &glyphs, interop::row_count y,
               interop::column_count columns, interop::column_count composition_x,
               interop::column_count composition_columns, interop::row_count composition_y, bool text_blink_on,
               bool reverse);

    [[nodiscard]] std::span<const run> runs() const noexcept
    {
        return runs_;
    }

    [[nodiscard]] std::u16string_view text_of(const run &value) const noexcept
    {
        return {text_.data() + value.text_offset, value.text_length};
    }

    [[nodiscard]] std::span<const uitext::text_color_span> spans_of(const run &value) const noexcept
    {
        return std::span<const uitext::text_color_span>{color_spans_}.subspan(value.color_span_begin,
                                                                              value.color_span_count);
    }

    [[nodiscard]] std::span<const uitext::color_atlas_region> color_regions_of(const run &value) const noexcept
    {
        return std::span<const uitext::color_atlas_region>{color_regions_}.subspan(value.color_region_begin,
                                                                                   value.color_region_count);
    }

  private:
    void reset_arena() noexcept;
    [[nodiscard]] static bool is_composition_column(interop::column_count x, interop::row_count y,
                                                    interop::column_count composition_x,
                                                    interop::column_count composition_columns,
                                                    interop::row_count composition_y) noexcept;
    [[nodiscard]] interop::column_count scan_run_end(
        const config::corehost_config &config, const config::color_scheme &scheme, const renderer_row_cache &rows,
        interop::row_count y, interop::column_count start, uitext::font_style run_style, bool run_blink_off,
        interop::render alpha, interop::column_count columns, interop::column_count composition_x,
        interop::column_count composition_columns, interop::row_count composition_y, bool text_blink_on,
        bool &needs_shaping);
    bool append_run_text(const config::corehost_config &config, const config::color_scheme &scheme,
                         const renderer_row_cache &rows, interop::row_count y, interop::column_count start,
                         interop::column_count end, config::console_color foreground, interop::text_offset &text_offset,
                         interop::text_length &text_length, bool reverse);
    void append_color_spans(const config::corehost_config &config, const config::color_scheme &scheme,
                            const renderer_row_cache &rows, interop::row_count y, interop::column_count start,
                            interop::column_count end, bool reverse);
    void find_color(const config::corehost_config &config, renderer_glyph_cache &glyphs, run &value,
                    std::u16string_view text);
    void append_run(const config::corehost_config &config, const config::color_scheme &scheme,
                    const renderer_row_cache &rows, renderer_glyph_cache &glyphs, interop::row_count y,
                    interop::column_count start, interop::column_count end, config::console_color foreground,
                    interop::render alpha, uitext::font_style style, bool blink_off, bool reverse);

    std::vector<run> runs_;
    std::u16string text_;
    std::vector<uitext::text_color_span> color_spans_;
    std::vector<uitext::color_atlas_region> color_regions_;
};

inline bool renderer_complex_run_state::is_composition_column(interop::column_count x, interop::row_count y,
                                                              interop::column_count composition_x,
                                                              interop::column_count composition_columns,
                                                              interop::row_count composition_y) noexcept
{
    return composition_columns != 0 && y == composition_y && x >= composition_x &&
           x - composition_x < composition_columns;
}

inline void renderer_complex_run_state::reset_arena() noexcept
{
    runs_.clear();
    text_.clear();
    color_spans_.clear();
    color_regions_.clear();
}

inline interop::column_count renderer_complex_run_state::scan_run_end(
    const config::corehost_config &config, const config::color_scheme &scheme, const renderer_row_cache &rows,
    interop::row_count y, interop::column_count start, uitext::font_style run_style, bool run_blink_off,
    interop::render alpha, interop::column_count columns, interop::column_count composition_x,
    interop::column_count composition_columns, interop::row_count composition_y, bool text_blink_on,
    bool &needs_shaping)
{
    auto x = start;
    while (x < columns)
    {
        const auto &value = rows.cell_at(x, y);
        if (is_composition_column(x, y, composition_x, composition_columns, composition_y) || value.has_image() ||
            (value.is_scalar() && uitext::box_drawing::contains(value.text_unit())))
        {
            break;
        }
        const auto &value_style = rows.style_of(value);
        if (text_style_font_style(value_style) != run_style || text_style_alpha(config, scheme, value_style) != alpha ||
            text_style_blink_off(config, value_style, text_blink_on) != run_blink_off)
        {
            break;
        }
        if (!value.is_continuation())
        {
            needs_shaping = needs_shaping || is_complex_cell(value);
        }
        ++x;
    }
    return x;
}

inline bool renderer_complex_run_state::append_run_text(
    const config::corehost_config &config, const config::color_scheme &scheme, const renderer_row_cache &rows,
    interop::row_count y, interop::column_count start, interop::column_count end, config::console_color foreground,
    interop::text_offset &text_offset, interop::text_length &text_length, bool reverse)
{
    text_offset = static_cast<interop::text_offset>(text_.size());
    bool uniform_foreground = true;
    for (auto index = start; index < end; ++index)
    {
        const auto &value = rows.cell_at(index, y);
        if (value.is_continuation())
        {
            continue;
        }
        const auto value_style = renderer_style(rows.style_of(value), reverse);
        const auto value_foreground = cell_foreground(config, scheme, value_style);
        if (value_foreground.r != foreground.r || value_foreground.g != foreground.g ||
            value_foreground.b != foreground.b)
        {
            uniform_foreground = false;
        }
        const auto value_text = rows.text_of(index, y);
        text_.append(value_text.data(), value_text.size());
    }
    text_length = static_cast<interop::text_length>(text_.size() - text_offset);
    assert(text_length != 0);
    return uniform_foreground;
}

inline void renderer_complex_run_state::append_color_spans(const config::corehost_config &config,
                                                           const config::color_scheme &scheme,
                                                           const renderer_row_cache &rows, interop::row_count y,
                                                           interop::column_count start, interop::column_count end,
                                                           bool reverse)
{
    interop::text_offset offset{};
    for (auto index = start; index < end; ++index)
    {
        const auto &value = rows.cell_at(index, y);
        if (value.is_continuation())
        {
            continue;
        }
        const auto value_style = renderer_style(rows.style_of(value), reverse);
        const auto value_foreground = cell_foreground(config, scheme, value_style);
        const auto value_text = rows.text_of(index, y);
        append_color_span(color_spans_, offset, value_text.size(), value_foreground);
        offset += static_cast<interop::text_offset>(value_text.size());
    }
}

inline void renderer_complex_run_state::find_color(const config::corehost_config &config, renderer_glyph_cache &glyphs,
                                                   run &value, std::u16string_view text)
{
    if (!config.font.color_emoji)
    {
        return;
    }
    const auto regions = glyphs.find_color(text, spans_of(value), packed_color(value.foreground));
    if (regions.empty())
    {
        return;
    }
    value.color = true;
    value.color_region_begin = static_cast<interop::element_count>(color_regions_.size());
    value.color_region_count = static_cast<interop::element_count>(regions.size());
    color_regions_.append_range(regions);
}

inline void renderer_complex_run_state::append_run(const config::corehost_config &config,
                                                   const config::color_scheme &scheme, const renderer_row_cache &rows,
                                                   renderer_glyph_cache &glyphs, interop::row_count y,
                                                   interop::column_count start, interop::column_count end,
                                                   config::console_color foreground, interop::render alpha,
                                                   uitext::font_style style, bool blink_off, bool reverse)
{
    const auto span_begin = static_cast<interop::element_count>(color_spans_.size());
    interop::text_offset text_offset{};
    interop::text_length text_length{};
    const auto uniform =
        append_run_text(config, scheme, rows, y, start, end, foreground, text_offset, text_length, reverse);
    if (!uniform)
    {
        append_color_spans(config, scheme, rows, y, start, end, reverse);
    }
    const auto span_count = static_cast<interop::element_count>(color_spans_.size() - span_begin);
    run value;
    value.start = start;
    value.end = end;
    value.text_offset = text_offset;
    value.text_length = text_length;
    value.color_span_begin = span_begin;
    value.color_span_count = span_count;
    value.foreground = foreground;
    value.alpha = alpha;
    value.style = style;
    value.blink_off = blink_off;
    find_color(config, glyphs, value, std::u16string_view{text_.data() + text_offset, text_length});
    runs_.push_back(value);
}

inline void renderer_complex_run_state::build(const config::corehost_config &config, const config::color_scheme &scheme,
                                              const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                              interop::row_count y, interop::column_count columns,
                                              interop::column_count composition_x,
                                              interop::column_count composition_columns,
                                              interop::row_count composition_y, bool text_blink_on, bool reverse)
{
    reset_arena();
    for (interop::column_count x = 0; x < columns;)
    {
        const auto &cell = rows.cell_at(x, y);
        if (cell.is_continuation() || is_composition_column(x, y, composition_x, composition_columns, composition_y) ||
            cell.has_image() || (cell.is_scalar() && uitext::box_drawing::contains(cell.text_unit())))
        {
            ++x;
            continue;
        }
        const auto cell_style = renderer_style(rows.style_of(cell), reverse);
        const auto foreground = cell_foreground(config, scheme, cell_style);
        const auto alpha = text_style_alpha(config, scheme, cell_style);
        const auto start = x;
        const auto run_style = text_style_font_style(cell_style);
        const auto blink_off = text_style_blink_off(config, cell_style, text_blink_on);
        bool needs_shaping = false;
        x = scan_run_end(config, scheme, rows, y, start, run_style, blink_off, alpha, columns, composition_x,
                         composition_columns, composition_y, text_blink_on, needs_shaping);
        assert(x > start);
        if (needs_shaping)
        {
            append_run(config, scheme, rows, glyphs, y, start, x, foreground, alpha, run_style, blink_off, reverse);
        }
    }
}

} // namespace corehost::window

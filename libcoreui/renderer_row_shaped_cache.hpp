#pragma once

#include "libinterop/render_geometry.hpp"
#include "libinterop/text_geometry.hpp"
#include "renderer_glyph_cache.hpp"
#include "libuitext/atlas_region.hpp"
#include "libuitext/text_engine.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace corehost::window
{
// Owns the cached shaped row runs and their flat text/color-span/atlas-region
// arenas. It returns only read-only region spans to the painter and releases
// atlas regions through the glyph cache when entries are evicted.
class renderer_row_shaped_cache
{
  public:
    void begin_frame(renderer_glyph_cache &glyphs, interop::row_count rows, bool reset_glyph_frame);

    [[nodiscard]] std::span<const uitext::atlas_region> find_or_insert(
        interop::row_count y, uitext::font_style style, std::u16string_view text,
        std::span<const uitext::text_color_span> color_spans, std::span<const uitext::text_cell_span> cells,
        renderer_glyph_cache &glyphs, bool &contains_color);

    void begin_row() noexcept;
    void finish_row(interop::row_count y, renderer_glyph_cache &glyphs);

  private:
    struct entry
    {
        std::uint64_t use_generation{};
        interop::text_offset text_offset{};
        interop::text_length text_length{};
        interop::element_count color_span_begin{};
        interop::element_count cell_span_begin{};
        interop::element_count region_begin{};
        interop::element_count region_count{};
        std::uint16_t color_span_count{};
        std::uint16_t cell_span_count{};
        interop::row_count row{};
        uitext::font_style style{uitext::font_style::regular};
    };

    static_assert(sizeof(entry) <= 40);

    void reset_cache() noexcept;
    void clear_cache(renderer_glyph_cache &glyphs, bool release);
    [[nodiscard]] std::u16string_view row_run_text_of(const entry &value) const noexcept;
    [[nodiscard]] std::span<const uitext::text_color_span> row_run_spans_of(const entry &value) const noexcept;
    [[nodiscard]] std::span<const uitext::text_cell_span> row_run_cells_of(const entry &value) const noexcept;
    [[nodiscard]] std::span<const uitext::atlas_region> row_run_regions_of(const entry &value) const noexcept;
    [[nodiscard]] entry *find_entry(interop::row_count y, uitext::font_style style, std::u16string_view text,
                                    std::span<const uitext::text_color_span> color_spans,
                                    std::span<const uitext::text_cell_span> cells) noexcept;
    void record_waste(const entry &value) noexcept;
    void append_entry(interop::row_count y, uitext::font_style style, std::u16string_view text,
                      std::span<const uitext::text_color_span> color_spans,
                      std::span<const uitext::text_cell_span> cells);
    [[nodiscard]] bool arena_needs_compaction() const noexcept;
    void copy_entry_to_arenas(entry &value, std::u16string &text, std::vector<uitext::text_color_span> &color_spans,
                              std::vector<uitext::text_cell_span> &cells, std::vector<uitext::atlas_region> &regions);
    void compact_arenas();
    void compact_arenas_if_needed();

    std::vector<entry> entries_;
    std::u16string text_;
    std::vector<uitext::text_color_span> color_spans_;
    std::vector<uitext::text_cell_span> cells_;
    std::vector<uitext::atlas_region> regions_;
    std::vector<uitext::atlas_region> shape_scratch_;
    interop::row_count rows_{};
    std::uint64_t glyph_generation_{};
    std::uint64_t text_waste_{};
    std::uint64_t color_span_waste_{};
    std::uint64_t cell_waste_{};
    std::uint64_t region_waste_{};
    std::uint64_t use_generation_{};
};

inline void renderer_row_shaped_cache::reset_cache() noexcept
{
    entries_.clear();
    text_.clear();
    color_spans_.clear();
    cells_.clear();
    regions_.clear();
    text_waste_ = 0;
    color_span_waste_ = 0;
    cell_waste_ = 0;
    region_waste_ = 0;
}

inline void renderer_row_shaped_cache::clear_cache(renderer_glyph_cache &glyphs, bool release)
{
    if (release)
    {
        for (const auto &value : entries_)
        {
            glyphs.release_row_runs(row_run_regions_of(value));
        }
    }
    reset_cache();
}

inline std::u16string_view renderer_row_shaped_cache::row_run_text_of(const entry &value) const noexcept
{
    return {text_.data() + value.text_offset, value.text_length};
}

inline std::span<const uitext::text_color_span> renderer_row_shaped_cache::row_run_spans_of(
    const entry &value) const noexcept
{
    return std::span<const uitext::text_color_span>{color_spans_}.subspan(value.color_span_begin,
                                                                          value.color_span_count);
}

[[nodiscard]] inline std::span<const uitext::text_cell_span> renderer_row_shaped_cache::row_run_cells_of(
    const entry &value) const noexcept
{
    return std::span<const uitext::text_cell_span>{cells_}.subspan(value.cell_span_begin, value.cell_span_count);
}

inline std::span<const uitext::atlas_region> renderer_row_shaped_cache::row_run_regions_of(
    const entry &value) const noexcept
{
    return std::span<const uitext::atlas_region>{regions_}.subspan(value.region_begin, value.region_count);
}

inline renderer_row_shaped_cache::entry *renderer_row_shaped_cache::find_entry(
    interop::row_count y, uitext::font_style style, std::u16string_view text,
    std::span<const uitext::text_color_span> color_spans, std::span<const uitext::text_cell_span> cells) noexcept
{
    for (auto &value : entries_)
    {
        if (value.row != y || value.style != style || row_run_text_of(value) != text)
        {
            continue;
        }
        const auto spans = row_run_spans_of(value);
        const auto stored_cells = row_run_cells_of(value);
        if (std::equal(spans.begin(), spans.end(), color_spans.begin(), color_spans.end()) &&
            std::equal(stored_cells.begin(), stored_cells.end(), cells.begin(), cells.end()))
        {
            return &value;
        }
    }
    return nullptr;
}

inline void renderer_row_shaped_cache::record_waste(const entry &value) noexcept
{
    text_waste_ += value.text_length;
    color_span_waste_ += value.color_span_count;
    cell_waste_ += value.cell_span_count;
    region_waste_ += value.region_count;
}

inline void renderer_row_shaped_cache::append_entry(interop::row_count y, uitext::font_style style,
                                                    std::u16string_view text,
                                                    std::span<const uitext::text_color_span> color_spans,
                                                    std::span<const uitext::text_cell_span> cells)
{
    entry value{};
    value.row = y;
    value.style = style;
    value.text_offset = static_cast<interop::text_offset>(text_.size());
    value.text_length = static_cast<interop::text_length>(text.size());
    text_.append(text);
    assert(color_spans.size() <= std::numeric_limits<std::uint16_t>::max());
    assert(cells.size() <= std::numeric_limits<std::uint16_t>::max());
    value.color_span_begin = static_cast<interop::element_count>(color_spans_.size());
    value.color_span_count = static_cast<std::uint16_t>(color_spans.size());
    color_spans_.append_range(color_spans);
    value.cell_span_begin = static_cast<interop::element_count>(cells_.size());
    value.cell_span_count = static_cast<std::uint16_t>(cells.size());
    cells_.append_range(cells);
    value.region_begin = static_cast<interop::element_count>(regions_.size());
    value.region_count = static_cast<interop::element_count>(shape_scratch_.size());
    value.use_generation = use_generation_;
    regions_.append_range(shape_scratch_);
    entries_.push_back(value);
}

inline std::span<const uitext::atlas_region> renderer_row_shaped_cache::find_or_insert(
    interop::row_count y, uitext::font_style style, std::u16string_view text,
    std::span<const uitext::text_color_span> color_spans, std::span<const uitext::text_cell_span> cells,
    renderer_glyph_cache &glyphs, bool &contains_color)
{
    contains_color = false;
    if (auto *value = find_entry(y, style, text, color_spans, cells))
    {
        value->use_generation = use_generation_;
        // A monochrome entry always has at least one region; an empty region
        // list identifies an entry that only records a color run.
        contains_color = value->region_count == 0;
        return row_run_regions_of(*value);
    }
    if (!glyphs.find_row_runs(text, style, shape_scratch_, color_spans, cells, &contains_color))
    {
        return {};
    }
    append_entry(y, style, text, color_spans, cells);
    return row_run_regions_of(entries_.back());
}

inline void renderer_row_shaped_cache::begin_row() noexcept
{
    ++use_generation_;
}

inline void renderer_row_shaped_cache::finish_row(interop::row_count y, renderer_glyph_cache &glyphs)
{
    for (auto entry = entries_.begin(); entry != entries_.end();)
    {
        if (entry->row != y || entry->use_generation == use_generation_)
        {
            ++entry;
            continue;
        }
        glyphs.release_row_runs(row_run_regions_of(*entry));
        record_waste(*entry);
        entry = entries_.erase(entry);
    }
}

inline void renderer_row_shaped_cache::begin_frame(renderer_glyph_cache &glyphs, interop::row_count rows,
                                                   bool reset_glyph_frame)
{
    const auto generation = glyphs.generation();
    const auto atlas_changed = glyph_generation_ != generation;
    glyph_generation_ = generation;
    if (rows_ != rows || atlas_changed)
    {
        clear_cache(glyphs, !atlas_changed);
        rows_ = rows;
        return;
    }
    if (reset_glyph_frame)
    {
        clear_cache(glyphs, true);
    }
    compact_arenas_if_needed();
}

inline bool renderer_row_shaped_cache::arena_needs_compaction() const noexcept
{
    if (text_waste_ == 0 && color_span_waste_ == 0 && cell_waste_ == 0 && region_waste_ == 0)
    {
        return false;
    }
    return text_waste_ * 2 >= text_.size() || color_span_waste_ * 2 >= color_spans_.size() ||
           cell_waste_ * 2 >= cells_.size() || region_waste_ * 2 >= regions_.size();
}

inline void renderer_row_shaped_cache::copy_entry_to_arenas(entry &value, std::u16string &text,
                                                            std::vector<uitext::text_color_span> &color_spans,
                                                            std::vector<uitext::text_cell_span> &cells,
                                                            std::vector<uitext::atlas_region> &regions)
{
    const auto old_text = row_run_text_of(value);
    const auto old_spans = row_run_spans_of(value);
    const auto old_cells = row_run_cells_of(value);
    const auto old_regions = row_run_regions_of(value);
    value.text_offset = static_cast<interop::text_offset>(text.size());
    value.text_length = static_cast<interop::text_length>(old_text.size());
    text.append(old_text.data(), old_text.size());
    value.color_span_begin = static_cast<interop::element_count>(color_spans.size());
    value.color_span_count = static_cast<std::uint16_t>(old_spans.size());
    color_spans.append_range(old_spans);
    value.cell_span_begin = static_cast<interop::element_count>(cells.size());
    value.cell_span_count = static_cast<std::uint16_t>(old_cells.size());
    cells.append_range(old_cells);
    value.region_begin = static_cast<interop::element_count>(regions.size());
    value.region_count = static_cast<interop::element_count>(old_regions.size());
    regions.append_range(old_regions);
}

inline void renderer_row_shaped_cache::compact_arenas()
{
    std::u16string text;
    std::vector<uitext::text_color_span> color_spans;
    std::vector<uitext::text_cell_span> cells;
    std::vector<uitext::atlas_region> regions;
    for (auto &value : entries_)
    {
        copy_entry_to_arenas(value, text, color_spans, cells, regions);
    }
    text_ = std::move(text);
    color_spans_ = std::move(color_spans);
    cells_ = std::move(cells);
    regions_ = std::move(regions);
    text_waste_ = 0;
    color_span_waste_ = 0;
    cell_waste_ = 0;
    region_waste_ = 0;
}

inline void renderer_row_shaped_cache::compact_arenas_if_needed()
{
    if (arena_needs_compaction())
    {
        compact_arenas();
    }
}

} // namespace corehost::window

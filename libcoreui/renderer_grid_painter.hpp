#pragma once

#include "libconfig/config.hpp"
#include "console_theme.hpp"
#include "libd3d12ui/d3d12_window_renderer.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_complex_run_state.hpp"
#include "renderer_row_shaped_cache.hpp"
#include "renderer_selection_span_state.hpp"
#include "renderer_text_style.hpp"
#include "libscreen/whitespace.hpp"
#include "renderer_quad_cache.hpp"
#include "renderer_quad_utils.hpp"
#include "renderer_presenter.hpp"
#include "renderer_row_cache.hpp"
#include "renderer_row_quad_cache.hpp"
#include "renderer_view.hpp"
#include "libinterop/window_geometry_calculations.hpp"
#include "libuitext/text_engine.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <string>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace corehost::window
{
// Builds the text and color quads for the visible cell grid. The painter owns
// the frame-local run/selection scratch and all per-cell painting decisions;
// the worker only supplies the immutable frame description.
class renderer_grid_painter
{
  public:
    struct frame
    {
        interop::column_count columns{};
        interop::row_count rows{};
        interop::virtual_row_index window_top_row{};
        interop::row_count window_start_slot{};
        std::u16string_view composition;
        interop::column_count composition_columns{};
        interop::column_count composition_x{};
        interop::row_count composition_y{};
        bool text_blink_on{true};
        uitext::cell_metrics metrics{};
    };

    renderer_grid_painter() = default;

    renderer_grid_painter(const renderer_grid_painter &) = delete;
    renderer_grid_painter &operator=(const renderer_grid_painter &) = delete;

    // Starts one content frame. It must be called once per content update, not
    // once per partial damage range: unchanged rows still reference the same
    // glyph/image frame, and multiple ranges belong to the same frame.
    void begin_frame(const config::corehost_config &config, const config::color_scheme &scheme,
                     const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                     renderer_presenter &presenter, const frame &value, bool reset_glyph_frame);
    // Initializes metrics for a selection-only pass without clearing the
    // transient glyph atlas used by cached text rows.
    void begin_selection_frame(const config::corehost_config &config, const config::color_scheme &scheme,
                               const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                               renderer_presenter &presenter, const frame &value);
    void update_glyph_scales(renderer_glyph_cache &glyphs);
    [[nodiscard]] interop::render cell_width() const noexcept
    {
        return frame_.metrics.advance;
    }
    [[nodiscard]] interop::render cell_height() const noexcept
    {
        return interop::cell_line_height(frame_.metrics.ascent, frame_.metrics.descent, frame_.metrics.line_gap);
    }
    // Paints one row into row-local background/selection/text caches and
    // returns whether the row contains blinking text.
    bool paint_row(const config::corehost_config &config, const config::color_scheme &scheme, const renderer_view &view,
                   const renderer_row_cache &rows, renderer_glyph_cache &glyphs, renderer_presenter &presenter,
                   renderer_row_quad_cache::row_layers &target, interop::row_count y);
    void clear_row_layers(renderer_row_quad_cache::row_layers &target) noexcept;
    void paint_row_cells(const config::corehost_config &config, const config::color_scheme &scheme,
                         const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                         renderer_presenter &presenter, interop::row_count y);
    void finish_row_paint(const config::corehost_config &config, const config::color_scheme &scheme,
                          const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                          renderer_presenter &presenter, interop::row_count y);
    // Rebuilds only the selection layer for a row; text and backgrounds stay
    // cached across selection-only frames.
    void paint_selection_row(const config::corehost_config &config, const config::color_scheme &scheme,
                             const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                             renderer_presenter &presenter, renderer_row_quad_cache::row_layers &target,
                             interop::row_count y);
    [[nodiscard]] std::span<const interop::row_count> transient_rows() const noexcept
    {
        return transient_rows_;
    }

  private:
    void paint_composition_highlight(const config::color_scheme &scheme, interop::row_count y);
    void paint_composition_run(const config::corehost_config &config, const config::color_scheme &scheme,
                               const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                               renderer_presenter &presenter, interop::row_count y);
    void paint_complex_text(const config::corehost_config &config, const config::color_scheme &scheme,
                            const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                            renderer_presenter &presenter, std::u16string_view text, interop::column_count start,
                            interop::row_count y, config::console_color foreground, interop::render alpha,
                            uitext::font_style style, std::span<const uitext::text_color_span> colors = {},
                            std::span<const uitext::text_cell_span> cells = {});
    void paint_complex_regions(const config::corehost_config &config, const config::color_scheme &scheme,
                               const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                               renderer_presenter &presenter, std::span<const uitext::atlas_region> regions,
                               interop::column_count start, interop::row_count y, config::console_color foreground,
                               interop::render alpha);
    void paint_complex_runs(const config::corehost_config &config, const config::color_scheme &scheme,
                            const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                            renderer_presenter &presenter, interop::row_count y);
    void paint_complex_run(const config::corehost_config &config, const config::color_scheme &scheme,
                           const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                           renderer_presenter &presenter, interop::row_count y,
                           const renderer_complex_run_state::run &run);
    void paint_cell(const config::corehost_config &config, const config::color_scheme &scheme,
                    const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                    renderer_presenter &presenter, interop::column_count x, interop::row_count y, bool complex);
    void paint_cell_content(const config::corehost_config &config, const config::color_scheme &scheme,
                            const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                            renderer_presenter &presenter, interop::column_count x, interop::row_count y,
                            const screen::cell &cell, const screen::text_style &style, config::console_color foreground,
                            interop::render text_alpha, bool complex);
    void paint_background(const config::corehost_config &config, const config::color_scheme &scheme,
                          const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                          renderer_presenter &presenter, interop::column_count x, interop::row_count y,
                          config::console_color background, screen::cell_width width);
    void paint_selection(interop::column_count x, interop::row_count y, config::console_color foreground,
                         config::console_color background, screen::cell_width width);
    void paint_selection_spans(const config::corehost_config &config, const config::color_scheme &scheme,
                               const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                               renderer_presenter &presenter, interop::row_count y);
    void paint_decorations(const config::corehost_config &config, const config::color_scheme &scheme,
                           const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                           renderer_presenter &presenter, interop::column_count x, interop::row_count y,
                           const screen::text_style &style, config::console_color foreground,
                           config::console_color background, screen::cell_width width, interop::render text_alpha);
    [[nodiscard]] static config::console_color decoration_color(const config::corehost_config &config,
                                                                const config::color_scheme &scheme,
                                                                const screen::text_style &style,
                                                                config::console_color foreground,
                                                                config::console_color background) noexcept;
    void paint_underline(interop::column_count x, interop::row_count y, screen::underline_style style,
                         config::console_color line_color, interop::render span, interop::render alpha);
    void paint_underline_style(screen::underline_style style, interop::render left, interop::render top,
                               interop::render line_width, config::console_color line_color, interop::render alpha);
    void paint_underline_dashes(interop::render left, interop::render top, interop::render line_width,
                                interop::render dash_width, interop::render step, config::console_color line_color,
                                interop::render alpha);
    void paint_strikethrough(const config::corehost_config &config, interop::column_count x, interop::row_count y,
                             config::console_color line_color, interop::render span, interop::render alpha);
    void paint_overline(interop::column_count x, interop::row_count y, config::console_color line_color,
                        interop::render span, interop::render alpha);
    void paint_solid_line(interop::render left, interop::render top, interop::render width, config::console_color color,
                          interop::render sample, interop::render alpha);
    void paint_image(const config::corehost_config &config, const config::color_scheme &scheme,
                     const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                     renderer_presenter &presenter, interop::column_count x, interop::row_count y,
                     const screen::cell &value);
    [[nodiscard]] static bool resolve_image(const renderer_view &view, const screen::cell &value,
                                            const screen::image_fragment *&fragment,
                                            const screen::image_pixels *&pixels) noexcept;
    bool prepare_image(const renderer_view &view, renderer_glyph_cache &glyphs, renderer_presenter &presenter,
                       std::uint32_t image_id, const screen::image_pixels &pixels);
    void append_image_quad(const screen::image_fragment &fragment, std::uint32_t image_id, interop::column_count x,
                           interop::row_count y);
    void paint_text(renderer_glyph_cache &glyphs, interop::column_count x, interop::row_count y,
                    const screen::cell &value, config::console_color foreground, interop::render alpha,
                    uitext::font_style style);
    [[nodiscard]] static const uitext::atlas_region *find_text_region(renderer_glyph_cache &glyphs, char16_t scalar,
                                                                      uitext::font_style style);
    void append_text_region_quad(renderer_glyph_cache &glyphs, interop::column_count x, interop::row_count y,
                                 const uitext::atlas_region &region, bool box_drawing, screen::cell_width width,
                                 config::console_color foreground, interop::render alpha);
    [[nodiscard]] d3d12ui::text_quad make_text_region_quad(const uitext::atlas_region &region, bool box_drawing,
                                                           screen::cell_width width, interop::column_count x,
                                                           interop::row_count y) const noexcept;
    // Rows are laid out on fractional pixel boundaries. Rounding the baseline
    // up pushes descenders below the row cell, where the next visual segment
    // can cover them at its clip boundary; flooring keeps glyphs inside the cell.
    [[nodiscard]] interop::render glyph_top(interop::row_count y, interop::render region_top) const noexcept;
    void append_color_region_quad(renderer_glyph_cache &glyphs, const uitext::color_atlas_region &region,
                                  interop::column_count x, interop::row_count y, interop::render alpha);
    void append_complex_region_quad(renderer_glyph_cache &glyphs, const uitext::atlas_region &region,
                                    interop::column_count x, interop::row_count y, config::console_color foreground,
                                    interop::render alpha);
    void paint_color_regions(renderer_glyph_cache &glyphs, std::span<const uitext::color_atlas_region> regions,
                             interop::column_count x, interop::row_count y, interop::render alpha);
    [[nodiscard]] bool is_composition_cell(interop::column_count x, interop::row_count y) const noexcept;

    renderer_quad_cache *target_{};
    renderer_quad_cache *text_target_{};
    renderer_quad_cache *selection_target_{};
    renderer_complex_run_state complex_runs_;
    renderer_row_shaped_cache row_shaped_;
    renderer_selection_span_state selection_spans_;
    std::vector<uitext::atlas_region> complex_regions_;
    std::vector<interop::row_count> transient_rows_;
    bool row_transient_{};
    frame frame_{};
    interop::render glyph_sample_{};
    interop::render color_scale_{};
    interop::render atlas_scale_{};
    bool reverse_{};
    bool row_has_blinking_{};
};

inline bool renderer_grid_painter::is_composition_cell(interop::column_count x, interop::row_count y) const noexcept
{
    return frame_.composition_columns != 0 && y == frame_.composition_y && x >= frame_.composition_x &&
           x - frame_.composition_x < frame_.composition_columns;
}

inline void renderer_grid_painter::append_complex_region_quad(renderer_glyph_cache &glyphs,
                                                              const uitext::atlas_region &region,
                                                              interop::column_count x, interop::row_count y,
                                                              config::console_color foreground, interop::render alpha)
{
    assert(region.width != 0 && region.height != 0);
    assert(region.x + region.width <= glyphs.atlas_size());
    assert(region.y + region.height <= glyphs.atlas_size());
    d3d12ui::text_quad quad{
        .x = static_cast<interop::render>(x) * cell_width() + static_cast<interop::render>(region.left),
        .y = glyph_top(y, static_cast<interop::render>(region.top)),
        .width = static_cast<interop::render>(region.width),
        .height = static_cast<interop::render>(region.height),
        .u0 = static_cast<interop::render>(region.x) * atlas_scale_,
        .v0 = static_cast<interop::render>(region.y) * atlas_scale_,
        .u1 = static_cast<interop::render>(region.x + region.width) * atlas_scale_,
        .v1 = static_cast<interop::render>(region.y + region.height) * atlas_scale_,
    };
    const auto color = region.color == uitext::no_glyph_color
                           ? foreground
                           : config::console_color{static_cast<std::uint8_t>(region.color >> 16),
                                                   static_cast<std::uint8_t>(region.color >> 8),
                                                   static_cast<std::uint8_t>(region.color)};
    quad_utils::set_tint(quad, color, alpha);
    text_target_->append_text(quad);
}

inline void renderer_grid_painter::paint_complex_regions(const config::corehost_config &config,
                                                         const config::color_scheme &scheme, const renderer_view &view,
                                                         const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                                         renderer_presenter &presenter,
                                                         std::span<const uitext::atlas_region> regions,
                                                         interop::column_count start, interop::row_count y,
                                                         config::console_color foreground, interop::render alpha)
{
    for (const auto &region : regions)
    {
        append_complex_region_quad(glyphs, region, start, y, foreground, alpha);
    }
}

inline void renderer_grid_painter::paint_complex_text(
    const config::corehost_config &config, const config::color_scheme &scheme, const renderer_view &view,
    const renderer_row_cache &rows, renderer_glyph_cache &glyphs, renderer_presenter &presenter,
    std::u16string_view text, interop::column_count start, interop::row_count y, config::console_color foreground,
    interop::render alpha, uitext::font_style style, std::span<const uitext::text_color_span> colors,
    std::span<const uitext::text_cell_span> cells)
{
    if (!glyphs.find_transient_runs(text, style, complex_regions_, colors, cells))
    {
        LOG2("transient shaped atlas fail y=%u start=%u text=%u", static_cast<unsigned>(y),
             static_cast<unsigned>(start), static_cast<unsigned>(text.size()));
        return;
    }
    row_transient_ = true;
    paint_complex_regions(config, scheme, view, rows, glyphs, presenter, complex_regions_, start, y, foreground, alpha);
}

inline void renderer_grid_painter::paint_complex_run(const config::corehost_config &config,
                                                     const config::color_scheme &scheme, const renderer_view &view,
                                                     const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                                     renderer_presenter &presenter, interop::row_count y,
                                                     const renderer_complex_run_state::run &run)
{
    const auto run_text = complex_runs_.text_of(run);
    const auto run_spans = complex_runs_.spans_of(run);
    const auto run_cells = complex_runs_.cells_of(run);
    bool contains_color{};
    const auto regions =
        row_shaped_.find_or_insert(y, run.style, run_text, run_spans, run_cells, glyphs, contains_color);
    if (contains_color)
    {
        if (config.font.color_emoji)
        {
            const auto color_regions = glyphs.find_color(run_text, run_spans, packed_color(run.foreground), run_cells);
            if (!color_regions.empty())
            {
                paint_color_regions(glyphs, color_regions, run.start, y, run.alpha);
                return;
            }
        }
        LOG2("color shaped run fallback y=%u start=%u text=%u spans=%u cells=%u", static_cast<unsigned>(y),
             static_cast<unsigned>(run.start), static_cast<unsigned>(run_text.size()),
             static_cast<unsigned>(run_spans.size()), static_cast<unsigned>(run_cells.size()));
        row_transient_ = true;
        paint_complex_text(config, scheme, view, rows, glyphs, presenter, run_text, run.start, y, run.foreground,
                           run.alpha, run.style, run_spans, run_cells);
        return;
    }
    if (!regions.empty())
    {
        paint_complex_regions(config, scheme, view, rows, glyphs, presenter, regions, run.start, y, run.foreground,
                              run.alpha);
        return;
    }
    LOG2("shaped row atlas fail y=%u start=%u text=%u spans=%u cells=%u", static_cast<unsigned>(y),
         static_cast<unsigned>(run.start), static_cast<unsigned>(run_text.size()),
         static_cast<unsigned>(run_spans.size()), static_cast<unsigned>(run_cells.size()));
    row_transient_ = true;
    paint_complex_text(config, scheme, view, rows, glyphs, presenter, run_text, run.start, y, run.foreground, run.alpha,
                       run.style, run_spans, run_cells);
}

inline void renderer_grid_painter::paint_complex_runs(const config::corehost_config &config,
                                                      const config::color_scheme &scheme, const renderer_view &view,
                                                      const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                                      renderer_presenter &presenter, interop::row_count y)
{
    row_shaped_.begin_row();
    for (const auto &run : complex_runs_.runs())
    {
        if (!run.blink_off)
        {
            paint_complex_run(config, scheme, view, rows, glyphs, presenter, y, run);
        }
    }
    row_shaped_.finish_row(y, glyphs);
}

inline void renderer_grid_painter::paint_composition_highlight(const config::color_scheme &scheme, interop::row_count y)
{
    if (y != frame_.composition_y || frame_.composition_columns == 0 || frame_.composition_x >= frame_.columns)
    {
        return;
    }
    const auto visible_columns = std::min<interop::column_count>(
        frame_.composition_columns, static_cast<interop::column_count>(frame_.columns - frame_.composition_x));
    target_->add_text_line(static_cast<interop::render>(frame_.composition_x) * cell_width(),
                           static_cast<interop::render>(y) * cell_height(),
                           cell_width() * static_cast<interop::render>(visible_columns), cell_height(),
                           composition_highlight_color(scheme.palette), glyph_sample_, 1.0f);
}

inline void renderer_grid_painter::paint_composition_run(const config::corehost_config &config,
                                                         const config::color_scheme &scheme, const renderer_view &view,
                                                         const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                                         renderer_presenter &presenter, interop::row_count y)
{
    if (y != frame_.composition_y || frame_.composition.empty() || frame_.composition_columns == 0)
    {
        return;
    }
    const auto foreground = foreground_color(renderer_style(rows.styles().at(screen::default_cell_style), reverse_),
                                             scheme.palette, config.text.bold_is_bright);

    paint_complex_text(config, scheme, view, rows, glyphs, presenter, frame_.composition, frame_.composition_x, y,
                       foreground, 1.0f, uitext::font_style::regular);
}

inline void renderer_grid_painter::update_glyph_scales(renderer_glyph_cache &glyphs)
{
    glyph_sample_ = 0.5f / static_cast<interop::render>(glyphs.atlas_size());
    color_scale_ = 1.0f / static_cast<interop::render>(glyphs.color_atlas_size());
    atlas_scale_ = 1.0f / static_cast<interop::render>(glyphs.atlas_size());
}

inline void renderer_grid_painter::begin_frame(const config::corehost_config &config,
                                               const config::color_scheme &scheme, const renderer_view &view,
                                               const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                               renderer_presenter &presenter, const frame &value,
                                               bool reset_glyph_frame)
{
    frame_ = value;
    reverse_ = view.screen_reversed();
    glyphs.begin_frame();
    transient_rows_.clear();
    row_shaped_.begin_frame(glyphs, value.rows, reset_glyph_frame);
    update_glyph_scales(glyphs);
}

inline void renderer_grid_painter::begin_selection_frame(const config::corehost_config &config,
                                                         const config::color_scheme &scheme, const renderer_view &view,
                                                         const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                                         renderer_presenter &presenter, const frame &value)
{
    frame_ = value;
    update_glyph_scales(glyphs);
}

inline void renderer_grid_painter::clear_row_layers(renderer_row_quad_cache::row_layers &target) noexcept
{
    target.background.clear();
    target.selection.clear();
    target.text.clear();
    target_ = &target.background;
    text_target_ = &target.text;
    selection_target_ = &target.selection;
    row_has_blinking_ = false;
    row_transient_ = false;
}

inline void renderer_grid_painter::paint_row_cells(const config::corehost_config &config,
                                                   const config::color_scheme &scheme, const renderer_view &view,
                                                   const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                                   renderer_presenter &presenter, interop::row_count y)
{
    std::size_t run_index = 0;
    const auto runs = complex_runs_.runs();
    for (interop::column_count x = 0; x < frame_.columns; ++x)
    {
        while (run_index < runs.size() && x >= runs[run_index].end)
        {
            ++run_index;
        }
        const bool complex = run_index < runs.size() && x >= runs[run_index].start;
        paint_cell(config, scheme, view, rows, glyphs, presenter, x, y, complex);
    }
}

inline void renderer_grid_painter::finish_row_paint(const config::corehost_config &config,
                                                    const config::color_scheme &scheme, const renderer_view &view,
                                                    const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                                    renderer_presenter &presenter, interop::row_count y)
{
    paint_selection_spans(config, scheme, view, rows, glyphs, presenter, y);
    paint_composition_highlight(scheme, y);
    target_ = text_target_;
    paint_complex_runs(config, scheme, view, rows, glyphs, presenter, y);
    paint_composition_run(config, scheme, view, rows, glyphs, presenter, y);
    if (row_transient_)
    {
        transient_rows_.push_back(interop::to_row_count(y));
    }
    target_ = nullptr;
    text_target_ = nullptr;
    selection_target_ = nullptr;
}

inline bool renderer_grid_painter::paint_row(const config::corehost_config &config, const config::color_scheme &scheme,
                                             const renderer_view &view, const renderer_row_cache &rows,
                                             renderer_glyph_cache &glyphs, renderer_presenter &presenter,
                                             renderer_row_quad_cache::row_layers &target, interop::row_count y)
{
    clear_row_layers(target);
    complex_runs_.build(config, scheme, rows, y, frame_.columns, frame_.composition_x, frame_.composition_columns,
                        frame_.composition_y, frame_.text_blink_on, reverse_);
    selection_spans_.build(view, rows, y, frame_.columns, frame_.rows, frame_.window_top_row, frame_.window_start_slot);
    paint_row_cells(config, scheme, view, rows, glyphs, presenter, y);
    finish_row_paint(config, scheme, view, rows, glyphs, presenter, y);
    return row_has_blinking_;
}

inline void renderer_grid_painter::paint_selection_row(const config::corehost_config &config,
                                                       const config::color_scheme &scheme, const renderer_view &view,
                                                       const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                                       renderer_presenter &presenter,
                                                       renderer_row_quad_cache::row_layers &target,
                                                       interop::row_count y)
{
    target.selection.clear();
    selection_target_ = &target.selection;
    selection_spans_.build(view, rows, y, frame_.columns, frame_.rows, frame_.window_top_row, frame_.window_start_slot);
    paint_selection_spans(config, scheme, view, rows, glyphs, presenter, y);
    selection_target_ = nullptr;
}

inline void renderer_grid_painter::paint_background(const config::corehost_config &config,
                                                    const config::color_scheme &scheme, const renderer_view &view,
                                                    const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                                    renderer_presenter &presenter, interop::column_count x,
                                                    interop::row_count y, config::console_color background,
                                                    screen::cell_width width)
{
    const auto &palette = scheme.palette;
    if (background.r == palette.default_background.r && background.g == palette.default_background.g &&
        background.b == palette.default_background.b)
    {
        return;
    }
    const auto sample = glyph_sample_;
    d3d12ui::text_quad quad{
        .x = static_cast<interop::render>(x) * cell_width(),
        .y = static_cast<interop::render>(y) * cell_height(),
        .width = cell_width() * (width == screen::cell_width::wide ? 2.0f : 1.0f),
        .height = cell_height(),
        .u0 = sample,
        .v0 = sample,
        .u1 = sample,
        .v1 = sample,
    };
    quad_utils::set_tint(quad, background);
    target_->append_text(quad);
}

inline void renderer_grid_painter::paint_selection(interop::column_count x, interop::row_count y,
                                                   config::console_color foreground, config::console_color background,
                                                   screen::cell_width width)
{
    const auto ends = selection_spans_.ends();
    if (x >= ends.size() || ends[x] <= x)
    {
        return;
    }
    const auto span = ends[x] - x;
    assert(selection_target_ != nullptr);
    const auto pixel_width = cell_width() * static_cast<interop::render>(width == screen::cell_width::wide ? 2 : span);
    const auto sample = glyph_sample_;
    selection_target_->add_text_line(static_cast<interop::render>(x) * cell_width(),
                                     static_cast<interop::render>(y) * cell_height(), pixel_width, cell_height(),
                                     blend_color(foreground, background, 0.35f), sample, 1.0f);
}

inline void renderer_grid_painter::paint_selection_spans(const config::corehost_config &config,
                                                         const config::color_scheme &scheme, const renderer_view &view,
                                                         const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                                         renderer_presenter &presenter, interop::row_count y)
{
    if (!view.selection().active)
    {
        return;
    }
    const auto ends = selection_spans_.ends();
    for (interop::column_count x = 0; x < ends.size(); ++x)
    {
        const auto end = ends[x];
        if (end <= x)
        {
            continue;
        }
        const auto &cell = rows.cell_at(x, y);
        const auto style = renderer_style(rows.style_of(cell), reverse_);
        const auto foreground = foreground_color(style, scheme.palette, config.text.bold_is_bright);
        const auto background = background_color(style, scheme.palette);
        paint_selection(x, y, foreground, background, cell.width());
    }
}

inline void renderer_grid_painter::paint_solid_line(interop::render left, interop::render top, interop::render width,
                                                    config::console_color color, interop::render sample,
                                                    interop::render alpha)
{
    target_->add_text_line(left, top, width, 1.0f, color, sample, alpha);
}

inline config::console_color renderer_grid_painter::decoration_color(const config::corehost_config &config,
                                                                     const config::color_scheme &scheme,
                                                                     const screen::text_style &style,
                                                                     config::console_color foreground,
                                                                     config::console_color background) noexcept
{
    if (style.underline.kind == screen::color_kind::default_color)
    {
        // foreground already includes cell_foreground's faint blend.
        return foreground;
    }
    auto color = resolve_color(style.underline, scheme.palette, true);
    if (quad_utils::has_attribute(style, screen::text_style_attribute::faint) &&
        scheme.palette.faint == config::faint_mode::blend_background)
    {
        color = blend_color(color, background, 0.5f);
    }
    return color;
}

inline void renderer_grid_painter::paint_underline_dashes(interop::render left, interop::render top,
                                                          interop::render line_width, interop::render dash_width,
                                                          interop::render step, config::console_color line_color,
                                                          interop::render alpha)
{
    for (interop::render offset = 0.0f; offset < line_width; offset += step)
    {
        target_->add_text_line(left + offset, top, std::min(dash_width, line_width - offset), 1.0f, line_color,
                               glyph_sample_, alpha);
    }
}

inline void renderer_grid_painter::paint_underline_style(screen::underline_style style, interop::render left,
                                                         interop::render top, interop::render line_width,
                                                         config::console_color line_color, interop::render alpha)
{
    switch (style)
    {
    case screen::underline_style::double_underline:
        paint_solid_line(left, top, line_width, line_color, glyph_sample_, alpha);
        paint_solid_line(left, top + 2.0f, line_width, line_color, glyph_sample_, alpha);
        break;
    case screen::underline_style::dotted:
        paint_underline_dashes(left, top, line_width, 2.0f, 4.0f, line_color, alpha);
        break;
    case screen::underline_style::dashed:
        paint_underline_dashes(left, top, line_width, 4.0f, 7.0f, line_color, alpha);
        break;
    case screen::underline_style::single:
    case screen::underline_style::curl:
    case screen::underline_style::default_style:
    case screen::underline_style::none:
    default:
        paint_solid_line(left, top, line_width, line_color, glyph_sample_, alpha);
        break;
    }
}

inline void renderer_grid_painter::paint_underline(interop::column_count x, interop::row_count y,
                                                   screen::underline_style style, config::console_color line_color,
                                                   interop::render span, interop::render alpha)
{
    const auto left = static_cast<interop::render>(x) * cell_width();
    const auto line_width = cell_width() * span;
    const auto top = static_cast<interop::render>(y) * cell_height() + frame_.metrics.ascent + 1.0f;
    paint_underline_style(style, left, top, line_width, line_color, alpha);
}

inline void renderer_grid_painter::paint_strikethrough(const config::corehost_config &config, interop::column_count x,
                                                       interop::row_count y, config::console_color line_color,
                                                       interop::render span, interop::render alpha)
{
    const auto left = static_cast<interop::render>(x) * cell_width();
    const auto line_width = cell_width() * span;
    const auto top = static_cast<interop::render>(y) * cell_height() + frame_.metrics.ascent * 0.5f;
    target_->add_text_line(left, top, line_width, 1.0f, line_color, glyph_sample_, alpha);
    if (config.text.strikethrough == config::text_strikethrough_style::double_underline)
    {
        target_->add_text_line(left, top + 2.0f, line_width, 1.0f, line_color, glyph_sample_, alpha);
    }
}

inline void renderer_grid_painter::paint_overline(interop::column_count x, interop::row_count y,
                                                  config::console_color line_color, interop::render span,
                                                  interop::render alpha)
{
    const auto left = static_cast<interop::render>(x) * cell_width();
    const auto line_width = cell_width() * span;
    const auto top = static_cast<interop::render>(y) * cell_height() + 1.0f;
    target_->add_text_line(left, top, line_width, 1.0f, line_color, glyph_sample_, alpha);
}

inline void renderer_grid_painter::paint_decorations(const config::corehost_config &config,
                                                     const config::color_scheme &scheme, const renderer_view &view,
                                                     const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                                     renderer_presenter &presenter, interop::column_count x,
                                                     interop::row_count y, const screen::text_style &style,
                                                     config::console_color foreground, config::console_color background,
                                                     screen::cell_width width, interop::render alpha)
{
    const auto span = width == screen::cell_width::wide ? 2.0f : 1.0f;
    const auto line_color = decoration_color(config, scheme, style, foreground, background);
    if (quad_utils::has_attribute(style, screen::text_style_attribute::overline))
    {
        paint_overline(x, y, foreground, span, alpha);
    }
    auto underline_style = style.underline_style;
    if (underline_style == screen::underline_style::default_style)
    {
        switch (config.text.underline)
        {
        case config::text_underline_style::none:
            underline_style = screen::underline_style::none;
            break;
        case config::text_underline_style::double_underline:
            underline_style = screen::underline_style::double_underline;
            break;
        case config::text_underline_style::curl:
            underline_style = screen::underline_style::curl;
            break;
        case config::text_underline_style::dotted:
            underline_style = screen::underline_style::dotted;
            break;
        case config::text_underline_style::dashed:
            underline_style = screen::underline_style::dashed;
            break;
        case config::text_underline_style::single:
        default:
            underline_style = screen::underline_style::single;
            break;
        }
    }
    if (quad_utils::has_attribute(style, screen::text_style_attribute::underline) &&
        underline_style != screen::underline_style::none)
    {
        paint_underline(x, y, underline_style, line_color, span, alpha);
    }
    if (quad_utils::has_attribute(style, screen::text_style_attribute::strikethrough) &&
        config.text.strikethrough != config::text_strikethrough_style::none)
    {
        paint_strikethrough(config, x, y, line_color, span, alpha);
    }
}

inline bool renderer_grid_painter::resolve_image(const renderer_view &view, const screen::cell &value,
                                                 const screen::image_fragment *&fragment,
                                                 const screen::image_pixels *&pixels) noexcept
{
    fragment = view.image_of(value);
    if (fragment == nullptr)
    {
        return false;
    }
    pixels = view.image_pixels(fragment->image_id);
    return pixels != nullptr && pixels->width != 0 && pixels->height != 0;
}

inline bool renderer_grid_painter::prepare_image(const renderer_view &view, renderer_glyph_cache &glyphs,
                                                 renderer_presenter &presenter, std::uint32_t image_id,
                                                 const screen::image_pixels &pixels)
{
    glyphs.mark_image_visible(image_id);
    if (glyphs.image_drawn(image_id))
    {
        return false;
    }
    const auto generation = view.image_generation(image_id);
    if (glyphs.image_generation(image_id) != generation)
    {
        if (!presenter.upload_image(image_id, pixels.rgba, interop::image_extent{pixels.width, pixels.height}))
        {
            row_transient_ = true;
            return false;
        }
        glyphs.set_image_generation(image_id, generation);
    }
    if (!glyphs.has_image(image_id))
    {
        row_transient_ = true;
        return false;
    }
    glyphs.mark_image_drawn(image_id);
    return true;
}

inline void renderer_grid_painter::append_image_quad(const screen::image_fragment &fragment, std::uint32_t image_id,
                                                     interop::column_count x, interop::row_count y)
{
    const auto image_columns = std::max<interop::image_dimension>((fragment.source_width + 7) / 8, 1);
    const auto image_rows = std::max<interop::image_dimension>((fragment.source_height + 15) / 16, 1);
    const auto quad = d3d12ui::text_quad{
        .x = static_cast<interop::render>(x) * cell_width(),
        .y = static_cast<interop::render>(y) * cell_height(),
        .width = cell_width() * static_cast<interop::render>(image_columns),
        .height = cell_height() * static_cast<interop::render>(image_rows),
        .u0 = 0.0f,
        .v0 = 0.0f,
        .u1 = 1.0f,
        .v1 = 1.0f,
    };
    text_target_->append_image(d3d12ui::image_quad{image_id, quad});
}

inline void renderer_grid_painter::paint_image(const config::corehost_config &config,
                                               const config::color_scheme &scheme, const renderer_view &view,
                                               const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                               renderer_presenter &presenter, interop::column_count x,
                                               interop::row_count y, const screen::cell &value)
{
    if (!config.graphics.sixel)
    {
        return;
    }
    const screen::image_fragment *fragment{};
    const screen::image_pixels *pixels{};
    if (!resolve_image(view, value, fragment, pixels))
    {
        return;
    }
    if (!prepare_image(view, glyphs, presenter, fragment->image_id, *pixels))
    {
        return;
    }
    append_image_quad(*fragment, fragment->image_id, x, y);
}

inline void renderer_grid_painter::append_color_region_quad(renderer_glyph_cache &glyphs,
                                                            const uitext::color_atlas_region &region,
                                                            interop::column_count x, interop::row_count y,
                                                            interop::render alpha)
{
    assert(region.width != 0 && region.height != 0);
    assert(region.x + region.width <= glyphs.color_atlas_size());
    assert(region.y + region.height <= glyphs.color_atlas_size());
    d3d12ui::text_quad quad{
        .x = std::round(static_cast<interop::render>(x) * cell_width() + static_cast<interop::render>(region.left)),
        .y = glyph_top(y, static_cast<interop::render>(region.top)),
        .width = static_cast<interop::render>(region.width),
        .height = static_cast<interop::render>(region.height),
        .u0 = static_cast<interop::render>(region.x) * color_scale_,
        .v0 = static_cast<interop::render>(region.y) * color_scale_,
        .u1 = static_cast<interop::render>(region.x + region.width) * color_scale_,
        .v1 = static_cast<interop::render>(region.y + region.height) * color_scale_,
    };
    // The color atlas already contains the final straight RGB for every layer,
    // including monochrome fallback layers colored with the cell foreground.
    // Tint only scales alpha; tinting with the same RGB again would square it.
    quad_utils::set_tint(quad, config::console_color{0xFF, 0xFF, 0xFF}, alpha);
    text_target_->append_color(quad);
}

inline void renderer_grid_painter::paint_color_regions(renderer_glyph_cache &glyphs,
                                                       std::span<const uitext::color_atlas_region> regions,
                                                       interop::column_count x, interop::row_count y,
                                                       interop::render alpha)
{
    if (regions.empty())
    {
        return;
    }
    for (const auto &region : regions)
    {
        append_color_region_quad(glyphs, region, x, y, alpha);
    }
}

inline const uitext::atlas_region *renderer_grid_painter::find_text_region(renderer_glyph_cache &glyphs,
                                                                           char16_t scalar, uitext::font_style style)
{
    const auto *region = glyphs.find_glyph(scalar, style);
    if (region == nullptr)
    {
        region = glyphs.find_transient(scalar, style);
    }
    return region;
}

inline interop::render renderer_grid_painter::glyph_top(interop::row_count y, interop::render region_top) const noexcept
{
    return std::floor(static_cast<interop::render>(y) * cell_height() + frame_.metrics.ascent + region_top);
}

inline d3d12ui::text_quad renderer_grid_painter::make_text_region_quad(const uitext::atlas_region &region,
                                                                       bool box_drawing, screen::cell_width width,
                                                                       interop::column_count x,
                                                                       interop::row_count y) const noexcept
{
    const auto left =
        box_drawing
            ? static_cast<interop::render>(x) * cell_width()
            : std::round(static_cast<interop::render>(x) * cell_width() + static_cast<interop::render>(region.left));
    const auto top = box_drawing ? static_cast<interop::render>(y) * cell_height()
                                 : glyph_top(y, static_cast<interop::render>(region.top));
    const auto quad_width = box_drawing ? cell_width() * (width == screen::cell_width::wide ? 2.0f : 1.0f)
                                        : static_cast<interop::render>(region.width);
    const auto quad_height = box_drawing ? cell_height() : static_cast<interop::render>(region.height);
    // Sample box masks from texel centers instead of the atlas border. This
    // keeps linear filtering from fading the edge texel to transparent at the
    // seam, without modifying the atlas padding.
    const auto uv_inset = box_drawing ? 0.5f : 0.0f;
    return d3d12ui::text_quad{
        .x = left,
        .y = top,
        .width = quad_width,
        .height = quad_height,
        .u0 = (static_cast<interop::render>(region.x) + uv_inset) * atlas_scale_,
        .v0 = (static_cast<interop::render>(region.y) + uv_inset) * atlas_scale_,
        .u1 = (static_cast<interop::render>(region.x + region.width) - uv_inset) * atlas_scale_,
        .v1 = (static_cast<interop::render>(region.y + region.height) - uv_inset) * atlas_scale_,
    };
}

inline void renderer_grid_painter::append_text_region_quad(renderer_glyph_cache &glyphs, interop::column_count x,
                                                           interop::row_count y, const uitext::atlas_region &region,
                                                           bool box_drawing, screen::cell_width width,
                                                           config::console_color foreground, interop::render alpha)
{
    assert(region.width != 0 && region.height != 0);
    assert(region.x + region.width <= glyphs.atlas_size());
    assert(region.y + region.height <= glyphs.atlas_size());
    auto quad = make_text_region_quad(region, box_drawing, width, x, y);
    quad_utils::set_tint(quad, foreground, alpha);
    text_target_->append_text(quad);
}

inline void renderer_grid_painter::paint_text(renderer_glyph_cache &glyphs, interop::column_count x,
                                              interop::row_count y, const screen::cell &value,
                                              config::console_color foreground, interop::render alpha,
                                              uitext::font_style style)
{
    if (value.is_blank())
    {
        return;
    }
    assert(value.is_scalar());
    const auto scalar = value.primary();
    const bool box_drawing = uitext::box_drawing::contains(scalar);
    assert(box_drawing || !is_complex_cell(value));
    if (!box_drawing && is_white_space(scalar))
    {
        return;
    }
    const auto *region = find_text_region(glyphs, scalar, style);
    if (region == nullptr)
    {
        return;
    }
    if (region->transient)
    {
        row_transient_ = true;
    }
    append_text_region_quad(glyphs, x, y, *region, box_drawing, value.width(), foreground, alpha);
}

inline void renderer_grid_painter::paint_cell_content(const config::corehost_config &config,
                                                      const config::color_scheme &scheme, const renderer_view &view,
                                                      const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                                                      renderer_presenter &presenter, interop::column_count x,
                                                      interop::row_count y, const screen::cell &cell,
                                                      const screen::text_style &style, config::console_color foreground,
                                                      interop::render text_alpha, bool complex)
{
    if (cell.has_image())
    {
        paint_image(config, scheme, view, rows, glyphs, presenter, x, y, cell);
        return;
    }
    if (config.text.blink_enable && quad_utils::has_attribute(style, screen::text_style_attribute::blink))
    {
        row_has_blinking_ = true;
        if (!frame_.text_blink_on)
        {
            return;
        }
    }
    if (complex)
    {
        return;
    }
    paint_text(glyphs, x, y, cell, foreground, text_alpha, text_style_font_style(style));
}

inline void renderer_grid_painter::paint_cell(const config::corehost_config &config, const config::color_scheme &scheme,
                                              const renderer_view &view, const renderer_row_cache &rows,
                                              renderer_glyph_cache &glyphs, renderer_presenter &presenter,
                                              interop::column_count x, interop::row_count y, bool complex)
{
    if (is_composition_cell(x, y))
    {
        return;
    }
    const auto &cell = rows.cell_at(x, y);
    if (cell.is_continuation())
    {
        return;
    }
    const auto style = renderer_style(rows.style_of(cell), reverse_);
    const auto &palette = scheme.palette;
    const auto foreground = cell_foreground(config, scheme, style);
    const auto background = background_color(style, palette);
    const auto text_alpha = text_style_alpha(config, scheme, style);
    paint_background(config, scheme, view, rows, glyphs, presenter, x, y, background, cell.width());
    paint_decorations(config, scheme, view, rows, glyphs, presenter, x, y, style, foreground, background, cell.width(),
                      text_alpha);
    paint_cell_content(config, scheme, view, rows, glyphs, presenter, x, y, cell, style, foreground, text_alpha,
                       complex);
}

} // namespace corehost::window

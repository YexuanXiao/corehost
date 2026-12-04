#pragma once

#include "config.hpp"
#include "console_theme.hpp"
#include "d3d12_window_renderer.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "renderer_quad_utils.hpp"
#include "renderer_presenter.hpp"
#include "renderer_row_cache.hpp"
#include "renderer_scroll_state.hpp"
#include "renderer_view.hpp"
#include "text_engine.hpp"
#include "utility/log.hpp"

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
using namespace quad_utils;
using namespace renderer_config;

// Builds the text and color quads for the visible cell grid. The painter owns
// the temporary composition cell buffer and all per-cell painting decisions;
// the worker only supplies the immutable frame description.
class renderer_grid_painter
{
  public:
    struct frame
    {
        std::size_t columns{};
        std::size_t rows{};
        screen::cell_hyperlink hovered_hyperlink{screen::no_cell_hyperlink};
        std::u16string_view composition;
        std::size_t composition_x{};
        std::size_t composition_y{};
        bool text_blink_on{true};
        uitext::cell_metrics metrics{};
    };

    renderer_grid_painter(const config::corehost_config &config, const config::color_scheme &scheme,
                          const renderer_view &view, const renderer_row_cache &rows, renderer_glyph_cache &glyphs,
                          const renderer_scroll_state &scroll, renderer_presenter &presenter) noexcept
        : config_{config}, scheme_{scheme}, view_{view}, rows_{rows}, glyphs_{glyphs}, scroll_{scroll},
          presenter_{presenter}
    {
    }

    renderer_grid_painter(const renderer_grid_painter &) = delete;
    renderer_grid_painter &operator=(const renderer_grid_painter &) = delete;

    // Starts a frame. Partial row updates must not reset the glyph/image
    // frame because unchanged rows still reference existing atlas regions.
    void begin_frame(const frame &value, bool reset_glyph_frame);
    // Paints one row into a row-local quad cache and returns whether the row
    // contains blinking text.
    bool paint_row(renderer_quad_cache &target, std::size_t y);
    [[nodiscard]] std::span<const std::size_t> transient_rows() const noexcept
    {
        return transient_rows_;
    }

  private:
    void build_composition_cells();
    void build_complex_runs(std::size_t y);
    void mark_composition_columns(std::size_t y);
    void paint_composition_run(std::size_t y);
    void paint_complex_text(std::u16string_view text, std::size_t start, std::size_t y,
                            config::console_color foreground, float alpha, bool bold);
    void paint_complex_regions(std::span<const uitext::atlas_region> regions, std::size_t start, std::size_t y,
                               config::console_color foreground, float alpha);
    void paint_complex_runs(std::size_t y);
    [[nodiscard]] static bool is_complex_cell(const screen::cell &value) noexcept;
    [[nodiscard]] std::u16string cell_text(const screen::cell &value) const;
    void append_cell_text(std::u16string &target, const screen::cell &value) const;
    [[nodiscard]] std::u16string cluster_text(std::size_t y, std::size_t start, std::size_t &end) const;
    void paint_cell(std::size_t x, std::size_t y);
    void paint_background(std::size_t x, std::size_t y, config::console_color background, screen::cell_width width);
    void paint_selection(std::size_t x, std::size_t y, config::console_color foreground,
                         config::console_color background, screen::cell_width width);
    void paint_decorations(std::size_t x, std::size_t y, const screen::text_style &style,
                           config::console_color foreground, config::console_color background, screen::cell_width width,
                           float text_alpha);
    void paint_solid_line(float left, float top, float width, config::console_color color, float sample, float alpha);
    void paint_image(std::size_t x, std::size_t y, const screen::cell &value);
    bool paint_text(std::size_t x, std::size_t y, const screen::cell &value, config::console_color foreground,
                    float text_alpha, bool bold);
    bool paint_color_glyph(std::size_t x, std::size_t y, const screen::cell &value, config::console_color foreground,
                           float text_alpha);
    bool paint_color_text(std::u16string_view text, std::size_t x, std::size_t y, config::console_color foreground,
                          float alpha);
    bool paint_color_regions(std::span<const uitext::color_atlas_region> regions, std::size_t x, std::size_t y,
                             config::console_color foreground, float alpha);
    [[nodiscard]] bool is_composition_cell(std::size_t x, std::size_t y) const noexcept;

    const config::corehost_config &config_;
    const config::color_scheme &scheme_;
    const renderer_view &view_;
    const renderer_row_cache &rows_;
    renderer_glyph_cache &glyphs_;
    renderer_quad_cache *target_{};
    const renderer_scroll_state &scroll_;
    renderer_presenter &presenter_;
    std::vector<screen::cell> composition_cells_;
    struct complex_run
    {
        std::size_t start{};
        std::u16string text;
        config::console_color foreground{};
        float alpha{1.0f};
        bool bold{};
        bool blink_off{};
        bool color{};
        std::vector<uitext::color_atlas_region> color_regions;
    };
    std::vector<complex_run> complex_runs_;
    std::vector<std::uint8_t> complex_columns_;
    std::vector<uitext::atlas_region> complex_regions_;
    struct row_shaped_run
    {
        std::u16string text;
        bool bold{};
        std::vector<uitext::atlas_region> regions;
    };
    std::vector<std::vector<row_shaped_run>> row_shaped_runs_;
    std::vector<std::size_t> transient_rows_;
    bool row_transient_{};
    const frame *frame_{};
    float cell_width_{};
    float cell_height_{};
    float scroll_shift_{};
    float glyph_sample_{};
    float color_scale_{};
    float atlas_scale_{};
    float text_alpha_{};
    bool has_blinking_text_{};
    bool row_has_blinking_{};
    bool reset_glyph_frame_{};
};

inline bool renderer_grid_painter::is_composition_cell(std::size_t x, std::size_t y) const noexcept
{
    return frame_ != nullptr && y == frame_->composition_y && x >= frame_->composition_x;
}

inline void renderer_grid_painter::build_composition_cells()
{
    composition_cells_.clear();
    if (frame_->composition.empty())
    {
        return;
    }
    composition_cells_.reserve(frame_->composition.size());
    for (const auto character : frame_->composition)
    {
        auto width = screen::char_width_for_mode<config::text_measurement::graphemes, true>(character);
        if (width <= 0)
        {
            continue;
        }
        if (width > 2)
        {
            width = 2;
        }
        composition_cells_.push_back(screen::cell::scalar(
            character, screen::default_cell_style, width == 2 ? screen::cell_width::wide : screen::cell_width::narrow));
        if (width == 2)
        {
            composition_cells_.push_back(screen::cell::tail(screen::default_cell_style));
        }
    }
}

inline std::u16string renderer_grid_painter::cluster_text(std::size_t y, std::size_t start, std::size_t &end) const
{
    const auto &first = rows_.cell_at(start, y, frame_->columns);
    if (!first.has_cluster())
    {
        end = start;
        return {};
    }

    const auto style_index = first.style();
    std::u16string text;
    end = start;
    while (end < frame_->columns)
    {
        const auto &value = rows_.cell_at(end, y, frame_->columns);
        if (!value.has_cluster() || is_composition_cell(end, y) || value.style() != style_index)
        {
            break;
        }
        text.append(cell_text(value));
        ++end;
    }
    return text;
}

inline void renderer_grid_painter::build_complex_runs(std::size_t y)
{
    const auto &palette = scheme_.palette;
    for (std::size_t x = 0; x < frame_->columns;)
    {
        const auto &cell = rows_.cell_at(x, y, frame_->columns);
        if (is_composition_cell(x, y) || cell.has_image() || uitext::box_drawing::contains(cell.primary()))
        {
            ++x;
            continue;
        }

        const auto style_index = cell.style();
        const auto &style = rows_.style_of(cell);
        auto foreground = foreground_color(style, palette, config_.text.bold_is_bright);
        auto alpha = 1.0f;
        if (has_attribute(style, screen::text_style_attribute::faint))
        {
            if (palette.faint == config::faint_mode::alpha)
            {
                alpha = 0.5f;
            }
            else
            {
                foreground = blend_color(foreground, background_color(style, palette), 0.5f);
            }
        }

        if (cell.has_cluster())
        {
            std::size_t end = x;
            auto text = cluster_text(y, x, end);
            const auto color_regions = glyphs_.find_color(text);
            if (!color_regions.empty())
            {
                complex_run run;
                run.start = x;
                run.text = std::move(text);
                run.foreground = foreground;
                run.alpha = alpha;
                run.bold = has_attribute(style, screen::text_style_attribute::bold);
                run.blink_off = config_.text.blink_enable &&
                                has_attribute(style, screen::text_style_attribute::blink) && !frame_->text_blink_on;
                run.color = true;
                run.color_regions.assign(color_regions.begin(), color_regions.end());
                for (auto index = x; index < end; ++index)
                {
                    complex_columns_[index] = 1;
                }
                complex_runs_.push_back(std::move(run));
                x = end;
                continue;
            }
        }

        const auto start = x;
        bool needs_shaping = false;
        while (x < frame_->columns)
        {
            const auto &value = rows_.cell_at(x, y, frame_->columns);
            if (is_composition_cell(x, y) || value.has_image() || value.style() != style_index ||
                uitext::box_drawing::contains(value.primary()))
            {
                break;
            }
            if (value.has_cluster() && !glyphs_.find_color(cell_text(value)).empty())
            {
                break;
            }
            if (!value.is_continuation())
            {
                needs_shaping = needs_shaping || is_complex_cell(value);
            }
            ++x;
        }

        if (!needs_shaping)
        {
            continue;
        }

        complex_run run;
        run.start = start;
        run.foreground = foreground;
        run.alpha = alpha;
        run.bold = has_attribute(style, screen::text_style_attribute::bold);
        run.blink_off = config_.text.blink_enable && has_attribute(style, screen::text_style_attribute::blink) &&
                        !frame_->text_blink_on;
        run.text.reserve(x - start);
        for (auto index = start; index < x; ++index)
        {
            const auto &value = rows_.cell_at(index, y, frame_->columns);
            if (!value.is_continuation())
            {
                append_cell_text(run.text, value);
            }
        }
        assert(!run.text.empty());
        for (auto index = start; index < x; ++index)
        {
            complex_columns_[index] = 1;
        }
        complex_runs_.push_back(std::move(run));
    }
}

inline void renderer_grid_painter::paint_complex_regions(std::span<const uitext::atlas_region> regions,
                                                         std::size_t start, std::size_t y,
                                                         config::console_color foreground, float alpha)
{
    const auto metrics = frame_->metrics;
    for (const auto &region : regions)
    {
        d3d12ui::text_quad quad{
            .x = static_cast<float>(start) * cell_width_ + static_cast<float>(region.left),
            .y = static_cast<float>(y) * cell_height_ + metrics.ascent + static_cast<float>(region.top) + scroll_shift_,
            .width = static_cast<float>(region.width),
            .height = static_cast<float>(region.height),
            .u0 = static_cast<float>(region.x) * atlas_scale_,
            .v0 = static_cast<float>(region.y) * atlas_scale_,
            .u1 = static_cast<float>(region.x + region.width) * atlas_scale_,
            .v1 = static_cast<float>(region.y + region.height) * atlas_scale_,
        };
        set_tint(quad, foreground, alpha);
        target_->append_text(quad);
    }
}

inline void renderer_grid_painter::paint_complex_text(std::u16string_view text, std::size_t start, std::size_t y,
                                                      config::console_color foreground, float alpha, bool bold)
{
    if (!glyphs_.find_transient_runs(text, bold, complex_regions_))
    {
        return;
    }
    row_transient_ = true;
    paint_complex_regions(complex_regions_, start, y, foreground, alpha);
}

inline void renderer_grid_painter::paint_complex_runs(std::size_t y)
{
    for (const auto &run : complex_runs_)
    {
        if (run.blink_off)
        {
            continue;
        }
        if (run.color)
        {
            row_transient_ =
                paint_color_regions(run.color_regions, run.start, y, run.foreground, run.alpha) || row_transient_;
            continue;
        }

        auto &row = row_shaped_runs_[y];
        const auto cached = std::find_if(row.begin(), row.end(), [&](const row_shaped_run &entry) {
            return entry.bold == run.bold && entry.text == run.text;
        });
        if (cached != row.end())
        {
            paint_complex_regions(cached->regions, run.start, y, run.foreground, run.alpha);
            continue;
        }

        row_shaped_run entry;
        entry.text = run.text;
        entry.bold = run.bold;
        if (!glyphs_.find_row_runs(entry.text, entry.bold, entry.regions))
        {
            row_transient_ = true;
            paint_complex_text(run.text, run.start, y, run.foreground, run.alpha, run.bold);
            continue;
        }
        paint_complex_regions(entry.regions, run.start, y, run.foreground, run.alpha);
        row.push_back(std::move(entry));
    }
}

inline void renderer_grid_painter::mark_composition_columns(std::size_t y)
{
    if (y != frame_->composition_y || frame_->composition.empty() || composition_cells_.empty())
    {
        return;
    }
    for (std::size_t index = 0; index < composition_cells_.size(); ++index)
    {
        const auto x = frame_->composition_x + index;
        if (x < complex_columns_.size())
        {
            complex_columns_[x] = 1;
        }
    }
}

inline void renderer_grid_painter::paint_composition_run(std::size_t y)
{
    if (y != frame_->composition_y || frame_->composition.empty() || composition_cells_.empty())
    {
        return;
    }
    const auto foreground =
        foreground_color(rows_.style_of(composition_cells_.front()), scheme_.palette, config_.text.bold_is_bright);
    paint_complex_text(frame_->composition, frame_->composition_x, y, foreground, 1.0f, false);
}

inline bool renderer_grid_painter::is_complex_cell(const screen::cell &value) noexcept
{
    return !value.is_blank() && !value.is_continuation() && !uitext::box_drawing::contains(value.primary()) &&
           (value.has_cluster() || !uitext::is_safe_glyph_cache_key(value.primary()));
}

inline std::u16string renderer_grid_painter::cell_text(const screen::cell &value) const
{
    if (value.has_cluster())
    {
        const auto cluster = rows_.cluster_of(value);
        return std::u16string{cluster.begin(), cluster.end()};
    }
    return std::u16string(1, value.primary());
}

inline void renderer_grid_painter::append_cell_text(std::u16string &target, const screen::cell &value) const
{
    if (value.has_cluster())
    {
        const auto cluster = rows_.cluster_of(value);
        target.append(cluster.begin(), cluster.end());
    }
    else
    {
        target.push_back(value.primary());
    }
}

inline void renderer_grid_painter::begin_frame(const frame &value, bool reset_glyph_frame)
{
    frame_ = &value;
    reset_glyph_frame_ = reset_glyph_frame;
    glyphs_.begin_frame();
    transient_rows_.clear();
    if (row_shaped_runs_.size() != value.rows)
    {
        row_shaped_runs_.clear();
        row_shaped_runs_.resize(value.rows);
    }
    else if (reset_glyph_frame_)
    {
        for (auto &row : row_shaped_runs_)
        {
            row.clear();
        }
    }
    if (reset_glyph_frame_)
    {
        has_blinking_text_ = false;
    }

    const auto metrics = value.metrics;
    cell_width_ = metrics.advance;
    cell_height_ = metrics.ascent + metrics.descent + metrics.line_gap;
    scroll_shift_ = -scroll_.fraction() * cell_height_;
    glyph_sample_ = 0.5f / static_cast<float>(glyphs_.atlas_size());
    color_scale_ = 1.0f / static_cast<float>(glyphs_.color_atlas_size());
    atlas_scale_ = 1.0f / static_cast<float>(glyphs_.atlas_size());
    build_composition_cells();
}

inline bool renderer_grid_painter::paint_row(renderer_quad_cache &target, std::size_t y)
{
    target.begin_frame();
    target_ = &target;
    row_has_blinking_ = false;
    row_transient_ = false;
    complex_columns_.assign(frame_->columns, 0);
    complex_runs_.clear();
    build_complex_runs(y);
    mark_composition_columns(y);
    for (std::size_t x = 0; x < frame_->columns; ++x)
    {
        paint_cell(x, y);
    }
    paint_complex_runs(y);
    paint_composition_run(y);
    if (row_transient_)
    {
        transient_rows_.push_back(y);
    }
    target_ = nullptr;
    has_blinking_text_ = has_blinking_text_ || row_has_blinking_;
    return row_has_blinking_;
}

inline void renderer_grid_painter::paint_background(std::size_t x, std::size_t y, config::console_color background,
                                                    screen::cell_width width)
{
    const auto &palette = scheme_.palette;
    if (background.r == palette.default_background.r && background.g == palette.default_background.g &&
        background.b == palette.default_background.b)
    {
        return;
    }
    const auto sample = glyph_sample_;
    d3d12ui::text_quad quad{
        .x = static_cast<float>(x) * cell_width_,
        .y = static_cast<float>(y) * cell_height_ + scroll_shift_,
        .width = cell_width_ * (width == screen::cell_width::wide ? 2.0f : 1.0f),
        .height = cell_height_,
        .u0 = sample,
        .v0 = sample,
        .u1 = sample,
        .v1 = sample,
    };
    set_tint(quad, background);
    target_->append_text(quad);
}

inline void renderer_grid_painter::paint_selection(std::size_t x, std::size_t y, config::console_color foreground,
                                                   config::console_color background, screen::cell_width width)
{
    const auto &selection = view_.selection();
    if (!selection.active)
    {
        return;
    }
    const auto view_top = scroll_.view_top(static_cast<double>(cell_height_));
    const auto virtual_row = static_cast<std::size_t>(std::max(0.0, std::floor(view_top + static_cast<double>(y))));
    if (!view_.selection_contains(x, virtual_row))
    {
        return;
    }
    const auto sample = glyph_sample_;
    target_->add_text_line(static_cast<float>(x) * cell_width_, static_cast<float>(y) * cell_height_ + scroll_shift_,
                           cell_width_ * (width == screen::cell_width::wide ? 2.0f : 1.0f), cell_height_,
                           blend_color(foreground, background, 0.35f), sample, 1.0f);
}

inline void renderer_grid_painter::paint_solid_line(float left, float top, float width, config::console_color color,
                                                    float sample, float alpha)
{
    target_->add_text_line(left, top, width, 1.0f, color, sample, alpha);
}

inline void renderer_grid_painter::paint_decorations(std::size_t x, std::size_t y, const screen::text_style &style,
                                                     config::console_color foreground, config::console_color background,
                                                     screen::cell_width width, float alpha)
{
    const auto metrics = frame_->metrics;
    const auto sample = glyph_sample_;
    const auto span = width == screen::cell_width::wide ? 2.0f : 1.0f;
    auto line_color = style.underline.kind == screen::color_kind::default_color
                          ? foreground
                          : resolve_color(style.underline, scheme_.palette, true);
    if (has_attribute(style, screen::text_style_attribute::faint) &&
        scheme_.palette.faint == config::faint_mode::blend_background)
    {
        line_color = blend_color(line_color, background, 0.5f);
    }
    if (has_attribute(style, screen::text_style_attribute::underline) &&
        config_.text.underline != config::text_underline_style::none)
    {
        const auto left = static_cast<float>(x) * cell_width_;
        const auto line_width = cell_width_ * span;
        const auto top = static_cast<float>(y) * cell_height_ + metrics.ascent + 1.0f + scroll_shift_;
        switch (config_.text.underline)
        {
        case config::text_underline_style::double_underline:
            paint_solid_line(left, top, line_width, line_color, sample, alpha);
            paint_solid_line(left, top + 2.0f, line_width, line_color, sample, alpha);
            break;
        case config::text_underline_style::dotted:
            for (float offset = 0.0f; offset < line_width; offset += 4.0f)
            {
                target_->add_text_line(left + offset, top, std::min(2.0f, line_width - offset), 1.0f, line_color,
                                       sample, alpha);
            }
            break;
        case config::text_underline_style::dashed:
            for (float offset = 0.0f; offset < line_width; offset += 7.0f)
            {
                target_->add_text_line(left + offset, top, std::min(4.0f, line_width - offset), 1.0f, line_color,
                                       sample, alpha);
            }
            break;
        case config::text_underline_style::single:
        case config::text_underline_style::curl:
        default:
            paint_solid_line(left, top, line_width, line_color, sample, alpha);
            break;
        }
    }
    if (has_attribute(style, screen::text_style_attribute::strikethrough) &&
        config_.text.strikethrough != config::text_strikethrough_style::none)
    {
        const auto left = static_cast<float>(x) * cell_width_;
        const auto line_width = cell_width_ * span;
        const auto top = static_cast<float>(y) * cell_height_ + metrics.ascent * 0.5f + scroll_shift_;
        target_->add_text_line(left, top, line_width, 1.0f, line_color, sample, alpha);
        if (config_.text.strikethrough == config::text_strikethrough_style::double_underline)
        {
            target_->add_text_line(left, top + 2.0f, line_width, 1.0f, line_color, sample, alpha);
        }
    }
}

inline void renderer_grid_painter::paint_image(std::size_t x, std::size_t y, const screen::cell &value)
{
    if (!config_.graphics.sixel)
    {
        return;
    }
    const auto *fragment = view_.image_of(value);
    const auto *pixels = fragment != nullptr ? view_.image_pixels(fragment->image_id) : nullptr;
    if (fragment == nullptr || pixels == nullptr || pixels->width == 0 || pixels->height == 0)
    {
        return;
    }
    const auto image_id = fragment->image_id;
    glyphs_.mark_image_visible(image_id);
    if (glyphs_.image_drawn(image_id))
    {
        return;
    }
    glyphs_.mark_image_drawn(image_id);
    const auto generation = view_.image_generation(image_id);
    if (glyphs_.image_generation(image_id) != generation)
    {
        if (presenter_.upload_image(image_id, pixels->rgba, pixels->width, pixels->height))
        {
            glyphs_.set_image_generation(image_id, generation);
        }
    }
    if (!glyphs_.has_image(image_id))
    {
        return;
    }
    const auto image_columns = std::max<std::size_t>((fragment->source_width + 7) / 8, 1);
    const auto image_rows = std::max<std::size_t>((fragment->source_height + 15) / 16, 1);
    const auto quad = d3d12ui::text_quad{
        .x = static_cast<float>(x) * cell_width_,
        .y = static_cast<float>(y) * cell_height_ + scroll_shift_,
        .width = cell_width_ * static_cast<float>(image_columns),
        .height = cell_height_ * static_cast<float>(image_rows),
        .u0 = 0.0f,
        .v0 = 0.0f,
        .u1 = 1.0f,
        .v1 = 1.0f,
    };
    target_->append_image(d3d12ui::image_quad{image_id, quad});
}

inline bool renderer_grid_painter::paint_color_text(std::u16string_view text, std::size_t x, std::size_t y,
                                                    config::console_color foreground, float alpha)
{
    if (!config_.font.color_emoji || text.empty())
    {
        return false;
    }
    return paint_color_regions(glyphs_.find_color(text), x, y, foreground, alpha);
}

inline bool renderer_grid_painter::paint_color_regions(std::span<const uitext::color_atlas_region> regions,
                                                       std::size_t x, std::size_t y, config::console_color foreground,
                                                       float alpha)
{
    if (regions.empty())
    {
        return false;
    }
    const auto scale = color_scale_;
    const auto metrics = frame_->metrics;
    for (const auto &region : regions)
    {
        d3d12ui::text_quad quad{
            .x = std::round(static_cast<float>(x) * cell_width_ + static_cast<float>(region.left)),
            .y = std::round(static_cast<float>(y) * cell_height_ + metrics.ascent + scroll_shift_ +
                            static_cast<float>(region.top)),
            .width = static_cast<float>(region.width),
            .height = static_cast<float>(region.height),
            .u0 = static_cast<float>(region.x) * scale,
            .v0 = static_cast<float>(region.y) * scale,
            .u1 = static_cast<float>(region.x + region.width) * scale,
            .v1 = static_cast<float>(region.y + region.height) * scale,
        };
        set_tint(quad, region.kind != 0 ? config::console_color{255, 255, 255} : foreground, alpha);
        target_->append_color(quad);
    }
    return true;
}

inline bool renderer_grid_painter::paint_color_glyph(std::size_t x, std::size_t y, const screen::cell &value,
                                                     config::console_color foreground, float alpha)
{
    if (!value.has_cluster())
    {
        return false;
    }
    const auto cluster = rows_.cluster_of(value);
    return paint_color_text(std::u16string_view{cluster.data(), cluster.size()}, x, y, foreground, alpha);
}

inline bool renderer_grid_painter::paint_text(std::size_t x, std::size_t y, const screen::cell &value,
                                              config::console_color foreground, float alpha, bool bold)
{
    std::u16string_view text;
    char16_t scalar{};
    if (value.has_cluster())
    {
        const auto cluster = rows_.cluster_of(value);
        text = std::u16string_view{cluster.data(), cluster.size()};
    }
    else if (value.is_blank())
    {
        return false;
    }
    else
    {
        scalar = value.primary();
        text = std::u16string_view{&scalar, 1};
    }

    if (paint_color_glyph(x, y, value, foreground, alpha))
    {
        row_transient_ = true;
        return true;
    }

    const auto *region =
        value.is_scalar() && !bold ? glyphs_.find_glyph(value.primary()) : glyphs_.find_transient(text, bold);
    if (region == nullptr && value.is_scalar())
    {
        region = glyphs_.find_transient(text, bold);
    }
    if (region == nullptr)
    {
        return true;
    }
    if (region->transient)
    {
        row_transient_ = true;
    }
    const auto metrics = frame_->metrics;
    const auto atlas_scale = atlas_scale_;
    const auto left = std::round(static_cast<float>(x) * cell_width_ + static_cast<float>(region->left));
    const auto top = std::round(static_cast<float>(y) * cell_height_ + metrics.ascent +
                                static_cast<float>(region->top) + scroll_shift_);
    d3d12ui::text_quad quad{
        .x = left,
        .y = top,
        .width = static_cast<float>(region->width),
        .height = static_cast<float>(region->height),
        .u0 = static_cast<float>(region->x) * atlas_scale,
        .v0 = static_cast<float>(region->y) * atlas_scale,
        .u1 = static_cast<float>(region->x + region->width) * atlas_scale,
        .v1 = static_cast<float>(region->y + region->height) * atlas_scale,
    };
    set_tint(quad, foreground, alpha);
    target_->append_text(quad);
    return true;
}

inline void renderer_grid_painter::paint_cell(std::size_t x, std::size_t y)
{
    const auto *cell_pointer = &rows_.cell_at(x, y, frame_->columns);
    bool composition_cell = false;
    if (is_composition_cell(x, y))
    {
        const auto offset = x - frame_->composition_x;
        if (offset < composition_cells_.size())
        {
            cell_pointer = &composition_cells_[offset];
            composition_cell = true;
        }
    }
    const auto &cell = *cell_pointer;
    if (cell.is_continuation())
    {
        return;
    }

    const auto &style = rows_.style_of(cell);
    const auto &palette = scheme_.palette;
    auto foreground = foreground_color(style, palette, config_.text.bold_is_bright);
    const auto background = background_color(style, palette);
    const auto bold = has_attribute(style, screen::text_style_attribute::bold);
    const auto faint = has_attribute(style, screen::text_style_attribute::faint);
    text_alpha_ = 1.0f;
    if (faint)
    {
        if (palette.faint == config::faint_mode::alpha)
        {
            text_alpha_ = 0.5f;
        }
        else
        {
            foreground = blend_color(foreground, background, 0.5f);
        }
    }

    paint_background(x, y, background, cell.width());
    if (composition_cell)
    {
        const auto sample = glyph_sample_;
        const auto span = cell.width() == screen::cell_width::wide ? 2.0f : 1.0f;
        target_->add_text_line(static_cast<float>(x) * cell_width_,
                               static_cast<float>(y) * cell_height_ + scroll_shift_, cell_width_ * span, cell_height_,
                               blend_color(palette.default_foreground, palette.default_background, 0.25f), sample,
                               1.0f);
    }
    paint_selection(x, y, foreground, background, cell.width());

    paint_decorations(x, y, style, foreground, background, cell.width(), text_alpha_);

    if (frame_->hovered_hyperlink != screen::no_cell_hyperlink && cell.hyperlink() == frame_->hovered_hyperlink)
    {
        const auto metrics = frame_->metrics;
        target_->add_text_line(static_cast<float>(x) * cell_width_,
                               static_cast<float>(y) * cell_height_ + metrics.ascent + 2.0f + scroll_shift_,
                               cell_width_ * (cell.width() == screen::cell_width::wide ? 2.0f : 1.0f), 1.0f, foreground,
                               glyph_sample_, 1.0f);
    }

    if (cell.has_image())
    {
        paint_image(x, y, cell);
        return;
    }

    if (config_.text.blink_enable && has_attribute(style, screen::text_style_attribute::blink))
    {
        has_blinking_text_ = true;
        row_has_blinking_ = true;
        if (!frame_->text_blink_on)
        {
            return;
        }
    }

    if (x < complex_columns_.size() && complex_columns_[x] != 0)
    {
        return;
    }

    (void)paint_text(x, y, cell, foreground, text_alpha_, bold);
}
} // namespace corehost::window

#pragma once

#include "libconfig/font_types.hpp"
#include "atlas_region.hpp"
#include "text_cell_span.hpp"
#include "font_style.hpp"
#include "libconfig/config.hpp"
#include "libinterop/render_geometry.hpp"
#include "libinterop/dpi.hpp"
#include "libconfig/window_types.hpp"
#include "utility/abi_string.hpp"
#include "win32/string.hpp"

#include <dwrite.h>
#include <dwrite_1.h>
#include <dwrite_2.h>
#include <dwrite_3.h>
#include <winrt/base.h>

#include <algorithm>
#include <bit>
#include <cassert>
#include <limits>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace corehost::uitext
{

struct text_color_span
{
    std::uint32_t offset{};
    std::uint32_t length{};
    std::uint32_t color{no_glyph_color};

    friend bool operator==(const text_color_span &, const text_color_span &) = default;
};

// Carries a monochrome foreground through IDWriteTextLayout::SetDrawingEffect
// without splitting the paragraph text.
class drawing_effect : public winrt::implements<drawing_effect, IUnknown>
{
  public:
    explicit drawing_effect(std::uint32_t color) noexcept : color_{color}
    {
    }

    [[nodiscard]] std::uint32_t color() const noexcept
    {
        return color_;
    }

  private:
    std::uint32_t color_{no_glyph_color};
};

struct cell_metrics
{
    interop::dip ascent{};
    interop::dip descent{};
    interop::dip line_gap{};
    interop::dip advance{};
};

struct glyph_bitmap
{
    interop::glyph_dimension width{};
    interop::glyph_dimension height{};
    std::int16_t left{};
    std::int16_t top{};
    std::span<const std::uint8_t> alpha;
    bool standard_font{};
    std::uint32_t color{no_glyph_color};
};

static_assert(sizeof(glyph_bitmap) == 32);

enum class glyph_color_kind : std::uint8_t
{
    monochrome,
    color,
};

struct color_glyph_bitmap
{
    std::span<const std::uint8_t> alpha;
    std::uint32_t rgb{0xFFFFFF};
    interop::glyph_dimension width{};
    interop::glyph_dimension height{};
    std::int16_t left{};
    std::int16_t top{};
    std::uint8_t alpha_scale{255};
    glyph_color_kind kind{glyph_color_kind::monochrome};
};

static_assert(sizeof(color_glyph_bitmap) <= 32);

// Owns the DirectWrite text format for one style.
class font_style_format
{
  public:
    void configure(IDWriteFactory6 &factory, IDWriteFontCollection2 &collection, IDWriteFontFallback &fallback,
                   const config::font_fallback &family, const std::array<config::font_axis, 5> &axes,
                   const std::u16string &locale_name, interop::dip pixel_size)
    {
        format_ = create_format(factory, collection, fallback, family, axes, locale_name, pixel_size);
    }

    [[nodiscard]] IDWriteTextFormat &format() const noexcept
    {
        assert(format_ != nullptr);
        return *format_;
    }

  private:
    [[nodiscard]] static winrt::com_ptr<IDWriteTextFormat3> create_format(
        IDWriteFactory6 &factory, IDWriteFontCollection2 &collection, IDWriteFontFallback &fallback,
        const config::font_fallback &family, const std::array<config::font_axis, 5> &axes,
        const std::u16string &locale_name, interop::dip pixel_size)
    {
        static_assert(sizeof(config::font_axis) == sizeof(DWRITE_FONT_AXIS_VALUE));
        const auto dwrite_axes = std::bit_cast<std::array<DWRITE_FONT_AXIS_VALUE, 5>>(axes);
        winrt::com_ptr<IDWriteTextFormat3> format;
        winrt::check_hresult(
            factory.CreateTextFormat(reinterpret_cast<const wchar_t *>(family.family.c_str()), &collection,
                                     dwrite_axes.data(), static_cast<UINT32>(dwrite_axes.size()), pixel_size,
                                     reinterpret_cast<const wchar_t *>(locale_name.c_str()), format.put()));
        winrt::check_hresult(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
        winrt::check_hresult(format->SetFontFallback(&fallback));
        return format;
    }

    winrt::com_ptr<IDWriteTextFormat3> format_;
};

// Header-only DirectWrite text layout and glyph-run rasterization.
//
// This class owns the DWrite factory/collection/fallback, per-style formats
// and the per-call rasterization scratch. Keyed glyph/color/row caches live
// outside it (cell_atlas, color_cell_atlas, renderer_row_shaped_cache) and
// borrow this engine. Keeping these together avoids duplicating DWrite state
// or passing the shaping/alignment scratch across objects.
//
// The family list is registered as DirectWrite's fallback chain, followed by
// the system fallback. IDWriteTextLayout then selects fonts and shapes the
// text. This code never probes fonts or characters itself.
//
// CJK fallback sizing is deliberately unresolved. Ghostty measures the
// ideograph advance ("水") per face and scales fallback font sizes to match
// the primary face's 2-cell ideograph width. Windows Terminal instead keeps
// the fallback glyph size and forces the shaped advance to 2 cells. The
// current implementation does neither.
class text_engine
{
  public:
    explicit text_engine(const config::corehost_config &config) : config_{config}, dpi_{interop::reference_dpi}
    {
        assert(config_.font.size > 0.0f);
        assert(config_.font.family_fallback_list.count != 0);
        winrt::check_hresult(::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory6),
                                                   reinterpret_cast<IUnknown **>(factory6_.put())));

        winrt::com_ptr<IDWriteRenderingParams> default_rendering_params;
        winrt::check_hresult(factory6_->CreateRenderingParams(default_rendering_params.put()));
        rendering_params_ = default_rendering_params.as<IDWriteRenderingParams1>();
        grayscale_enhanced_contrast_ = rendering_params_->GetGrayscaleEnhancedContrast();
        gamma_ratios_ = gamma_ratios_for(rendering_params_->GetGamma());

        winrt::check_hresult(
            factory6_->GetSystemFontCollection(FALSE, DWRITE_FONT_FAMILY_MODEL_TYPOGRAPHIC, collection_.put()));
        winrt::com_ptr<IDWriteFontFallbackBuilder> builder;
        winrt::check_hresult(factory6_->CreateFontFallbackBuilder(builder.put()));

        const auto count = fallback_count();
        for (std::size_t index = 0; index < count; ++index)
        {
            const auto &entry = config_.font.family_fallback_list.entries[index];
            assert(!entry.family.empty());
            assert(entry.range.first <= entry.range.last);
            const DWRITE_UNICODE_RANGE range{entry.range.first, entry.range.last};
            const WCHAR *name = reinterpret_cast<const wchar_t *>(entry.family.c_str());
            winrt::check_hresult(builder->AddMapping(&range, 1, &name, 1, collection_.get()));
        }

        winrt::com_ptr<IDWriteFontFallback> system_fallback;
        winrt::check_hresult(factory6_->GetSystemFontFallback(system_fallback.put()));
        winrt::check_hresult(builder->AddMappings(system_fallback.get()));

        winrt::check_hresult(builder->CreateFontFallback(fallback_.put()));
        metrics_ = resolve_base_family();
        mono_renderer_ = winrt::make_self<run_renderer>(*this, false);
        color_renderer_ = winrt::make_self<run_renderer>(*this, true);
    }

    text_engine(const text_engine &) = delete;
    text_engine &operator=(const text_engine &) = delete;

    [[nodiscard]] const cell_metrics &metrics() const noexcept
    {
        return metrics_;
    }

    [[nodiscard]] float grayscale_enhanced_contrast() const noexcept
    {
        return grayscale_enhanced_contrast_;
    }

    [[nodiscard]] const std::array<interop::render, 4> &gamma_ratios() const noexcept
    {
        return gamma_ratios_;
    }

    void set_dpi(std::uint32_t dpi)
    {
        assert(dpi != 0);
        if (dpi == dpi_)
        {
            return;
        }
        dpi_ = dpi;
        metrics_ = resolve_base_family();
    }

    bool rasterize(std::u16string_view text, std::vector<glyph_bitmap> &out, font_style style = font_style::regular,
                   std::span<const text_color_span> colors = {}, std::span<const text_cell_span> cells = {},
                   bool detect_color = false)
    {
        const auto italic = font_style_italic(style);
        out.clear();
        regions_.clear();
        alpha_storage_.clear();
        cell_spans_ = cells;
        detect_color_ = detect_color && config_.font.color_emoji && !cells.empty();
        color_glyphs_ = false;
        if (!cell_spans_.empty())
        {
            begin_glyph_alignment();
        }

        assert(!text.empty());

        winrt::com_ptr<IDWriteTextLayout> layout;
        winrt::check_hresult(
            factory6_->CreateTextLayout(reinterpret_cast<const WCHAR *>(text.data()), static_cast<UINT32>(text.size()),
                                        &style_format(style).format(), 100000.0f, 100000.0f, layout.put()));
        if (italic)
        {
            winrt::check_hresult(layout->SetFontStyle(DWRITE_FONT_STYLE_OBLIQUE,
                                                      DWRITE_TEXT_RANGE{0, static_cast<UINT32>(text.size())}));
        }

        for (const auto &span : colors)
        {
            assert(span.length != 0);
            assert(span.offset + span.length <= text.size());
            set_drawing_effect(*layout.get(), DWRITE_TEXT_RANGE{span.offset, span.length}, span.color);
        }

        winrt::check_hresult(layout->Draw(nullptr, mono_renderer_.get(), 0.0f, 0.0f));
        if (!cell_spans_.empty())
        {
            if (color_glyphs_)
            {
                pending_runs_.clear();
                units_.clear();
            }
            else
            {
                finish_glyph_alignment();
            }
        }

        out.reserve(regions_.size());
        for (const auto &region : regions_)
        {
            out.push_back(glyph_bitmap{
                .width = region.width,
                .height = region.height,
                .left = region.left,
                .top = region.top,
                .alpha = std::span<const std::uint8_t>{alpha_storage_.data() + region.offset, region.size},
                .standard_font = region.standard_font,
                .color = region.color,
            });
        }
        const auto result = color_glyphs_;
        detect_color_ = false;
        cell_spans_ = {};
        return result;
    }

    void rasterize_color(std::u16string_view text, std::vector<color_glyph_bitmap> &out,
                         std::span<const text_color_span> colors, std::uint32_t foreground,
                         std::span<const text_cell_span> cells = {})
    {
        out.clear();
        color_layers_.clear();
        color_alpha_storage_.clear();
        detect_color_ = false;
        color_glyphs_ = false;
        cell_spans_ = cells;
        if (!cell_spans_.empty())
        {
            begin_glyph_alignment();
        }

        assert(!text.empty());
        assert(foreground != no_glyph_color);

        winrt::com_ptr<IDWriteTextLayout> layout;
        winrt::check_hresult(factory6_->CreateTextLayout(
            reinterpret_cast<const WCHAR *>(text.data()), static_cast<UINT32>(text.size()),
            &style_format(font_style::regular).format(), 100000.0f, 100000.0f, layout.put()));

        set_drawing_effect(*layout.get(), DWRITE_TEXT_RANGE{0, static_cast<UINT32>(text.size())}, foreground);
        for (const auto &span : colors)
        {
            assert(span.length != 0);
            assert(span.offset + span.length <= text.size());
            set_drawing_effect(*layout.get(), DWRITE_TEXT_RANGE{span.offset, span.length}, span.color);
        }

        winrt::check_hresult(layout->Draw(nullptr, color_renderer_.get(), 0.0f, 0.0f));
        if (!cell_spans_.empty())
        {
            finish_glyph_alignment();
        }

        out.reserve(color_layers_.size());
        for (const auto &layer : color_layers_)
        {
            out.push_back(color_glyph_bitmap{
                .alpha = std::span<const std::uint8_t>{color_alpha_storage_.data() + layer.offset, layer.size},
                .rgb = layer.rgb,
                .width = layer.width,
                .height = layer.height,
                .left = layer.left,
                .top = layer.top,
                .alpha_scale = layer.alpha_scale,
                .kind = layer.kind,
            });
        }
        cell_spans_ = {};
    }

  private:
    struct cell_window
    {
        std::size_t begin{};
        std::size_t end{};
    };

    struct pending_glyph_range
    {
        std::uint32_t begin{};
        std::uint32_t end{};
    };

    struct pending_glyph_group
    {
        std::uint32_t cell_begin{};
        std::uint32_t cell_end{};
        std::uint32_t range_begin{};
        std::uint32_t range_end{};
        float natural_left{};
        float natural_advance{};
    };

    struct pending_glyph_unit
    {
        std::uint32_t cell_begin{};
        std::uint32_t cell_end{};
        std::uint32_t glyph_begin{};
        std::uint32_t glyph_end{};
        std::uint32_t min_column{};
        std::uint32_t max_column{};
        bool complex{};
        bool whitespace{};
        float natural_left{};
        float natural_advance{};
    };

    // DWrite invokes DrawGlyphRun in logical order, while the grid target needs
    // the global visual cell order after all glyph runs have reported bidi
    // levels. Keep the current glyph runs until Draw returns, then align and
    // rasterize each run once.
    struct pending_glyph_run
    {
        winrt::com_ptr<IDWriteFontFace> font_face;
        float font_em_size{};
        float baseline_x{};
        float baseline_y{};
        std::uint32_t color{};
        std::uint32_t bidi_level{};
        std::uint32_t cell_begin{};
        std::uint32_t cell_end{};
        bool sideways{};
        bool color_glyphs{};
        std::vector<UINT16> glyph_indices;
        std::vector<float> glyph_advances;
        std::vector<DWRITE_GLYPH_OFFSET> glyph_offsets;
        std::vector<pending_glyph_range> ranges;
        std::vector<pending_glyph_group> groups;
    };

    class run_renderer : public winrt::implements<run_renderer, IDWriteTextRenderer>
    {
      public:
        explicit run_renderer(text_engine &owner, bool color_mode) noexcept : owner_{owner}, color_mode_{color_mode}
        {
        }

        HRESULT IsPixelSnappingDisabled(void *, BOOL *disabled) noexcept
        {
            *disabled = TRUE;
            return S_OK;
        }

        HRESULT GetCurrentTransform(void *, DWRITE_MATRIX *transform) noexcept
        {
            *transform = DWRITE_MATRIX{1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
            return S_OK;
        }

        HRESULT GetPixelsPerDip(void *, FLOAT *pixels_per_dip) noexcept
        {
            *pixels_per_dip = 1.0f;
            return S_OK;
        }

        HRESULT DrawGlyphRun(void *, FLOAT baseline_x, FLOAT baseline_y, DWRITE_MEASURING_MODE,
                             const DWRITE_GLYPH_RUN *glyph_run, const DWRITE_GLYPH_RUN_DESCRIPTION *description,
                             IUnknown *drawing_effect_object) noexcept
        {
            if (owner_.color_glyphs_)
            {
                return S_OK;
            }
            if (glyph_run != nullptr && glyph_run->glyphCount != 0)
            {
                assert(description != nullptr);
                auto color = no_glyph_color;
                if (drawing_effect_object != nullptr)
                {
                    color = static_cast<drawing_effect *>(drawing_effect_object)->color();
                }
                if (owner_.cell_spans_.empty())
                {
                    if (color_mode_)
                    {
                        owner_.rasterize_color_run(*glyph_run, baseline_x, baseline_y, color);
                    }
                    else
                    {
                        owner_.rasterize_run(*glyph_run, baseline_x, 0.0f, color);
                    }
                }
                else
                {
                    if (!color_mode_ && owner_.detect_color_ && owner_.glyph_run_has_color(*glyph_run))
                    {
                        owner_.color_glyphs_ = true;
                        return S_OK;
                    }
                    owner_.collect_glyph_run(*glyph_run, *description, baseline_x, baseline_y, color, color_mode_);
                }
            }
            return S_OK;
        }

        HRESULT DrawUnderline(void *, FLOAT, FLOAT, const DWRITE_UNDERLINE *, IUnknown *) noexcept
        {
            return S_OK;
        }

        HRESULT DrawStrikethrough(void *, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH *, IUnknown *) noexcept
        {
            return S_OK;
        }

        HRESULT DrawInlineObject(void *, FLOAT, FLOAT, IDWriteInlineObject *, BOOL, BOOL, IUnknown *) noexcept
        {
            return S_OK;
        }

      private:
        text_engine &owner_;
        bool color_mode_{};
    };

    struct color_layer
    {
        interop::element_count offset{};
        interop::element_count size{};
        std::uint32_t rgb{0xFFFFFF};
        interop::glyph_dimension width{};
        interop::glyph_dimension height{};
        interop::glyph_dimension left{};
        interop::glyph_dimension top{};
        std::uint8_t alpha_scale{255};
        glyph_color_kind kind{glyph_color_kind::monochrome};
    };

    static_assert(sizeof(color_layer) == 24);

    struct glyph_region
    {
        interop::glyph_dimension width{};
        interop::glyph_dimension height{};
        interop::glyph_dimension left{};
        interop::glyph_dimension top{};
        interop::element_count offset{};
        interop::element_count size{};
        std::uint32_t color{no_glyph_color};
        bool standard_font{};
    };

    static_assert(sizeof(glyph_region) == 24);

    // The layout keeps its own reference to the drawing effect, so the local
    // COM object can be released as soon as SetDrawingEffect returns.
    static void set_drawing_effect(IDWriteTextLayout &layout, DWRITE_TEXT_RANGE range, std::uint32_t color)
    {
        auto effect = winrt::make_self<drawing_effect>(color);
        winrt::check_hresult(layout.SetDrawingEffect(effect.get(), range));
    }

    [[nodiscard]] font_style_format &style_format(font_style style) noexcept
    {
        return style_formats_[static_cast<std::size_t>(style)];
    }

    [[nodiscard]] const font_style_format &style_format(font_style style) const noexcept
    {
        return style_formats_[static_cast<std::size_t>(style)];
    }

    [[nodiscard]] std::size_t fallback_count() const noexcept
    {
        return std::clamp<std::size_t>(config_.font.family_fallback_list.count, 1, config::max_font_fallbacks);
    }

    [[nodiscard]] interop::dip pixel_size() const noexcept
    {
        return config_.font.size * interop::dpi_scale(dpi_);
    }

    [[nodiscard]] cell_metrics resolve_base_family()
    {
        face_modes_.clear();
        const std::array<const std::array<config::font_axis, 5> *, 4> style_axes{
            &config_.font.variation, &config_.font.variation_bold, &config_.font.variation_italic,
            &config_.font.variation_bold_italic};
        const auto count = fallback_count();
        for (std::size_t index = 0; index < count; ++index)
        {
            const auto &family = config_.font.family_fallback_list.entries[index];
            UINT32 family_index = 0;
            BOOL exists = FALSE;
            winrt::check_hresult(collection_->FindFamilyName(reinterpret_cast<const wchar_t *>(family.family.c_str()),
                                                             &family_index, &exists));
            if (exists == FALSE)
            {
                continue;
            }

            for (std::size_t style_index = 0; style_index < style_formats_.size(); ++style_index)
            {
                style_formats_[style_index].configure(*factory6_.get(), *collection_.get(), *fallback_.get(), family,
                                                      *style_axes[style_index], config_.font.lang_id, pixel_size());
            }

            winrt::com_ptr<IDWriteFontFamily> font_family;
            winrt::check_hresult(collection_->GetFontFamily(family_index, font_family.put()));
            winrt::com_ptr<IDWriteFont> font;
            winrt::check_hresult(font_family->GetFirstMatchingFont(
                DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, font.put()));
            winrt::com_ptr<IDWriteFontFace> base_face;
            winrt::check_hresult(font->CreateFontFace(base_face.put()));
            base_face_ = base_face;
            return measure_face(*base_face.get(), pixel_size());
        }

        assert(false);
        winrt::throw_hresult(DWRITE_E_NOFONT);
    }

    [[nodiscard]] static std::array<float, 4> gamma_ratios_for(float gamma) noexcept
    {
        // Same table and normalization as Windows Terminal's
        // DWrite_GetGammaRatios; the shader applies the matching polynomial.
        static constexpr float ratios[13][4]{
            {0.0000f / 4.f, 0.0000f / 4.f, 0.0000f / 4.f, 0.0000f / 4.f},
            {0.0166f / 4.f, -0.0807f / 4.f, 0.2227f / 4.f, -0.0751f / 4.f},
            {0.0350f / 4.f, -0.1760f / 4.f, 0.4325f / 4.f, -0.1370f / 4.f},
            {0.0543f / 4.f, -0.2821f / 4.f, 0.6302f / 4.f, -0.1876f / 4.f},
            {0.0739f / 4.f, -0.3963f / 4.f, 0.8167f / 4.f, -0.2287f / 4.f},
            {0.0933f / 4.f, -0.5161f / 4.f, 0.9926f / 4.f, -0.2616f / 4.f},
            {0.1121f / 4.f, -0.6395f / 4.f, 1.1588f / 4.f, -0.2877f / 4.f},
            {0.1300f / 4.f, -0.7649f / 4.f, 1.3159f / 4.f, -0.3080f / 4.f},
            {0.1469f / 4.f, -0.8911f / 4.f, 1.4644f / 4.f, -0.3234f / 4.f},
            {0.1627f / 4.f, -1.0170f / 4.f, 1.6051f / 4.f, -0.3347f / 4.f},
            {0.1773f / 4.f, -1.1420f / 4.f, 1.7385f / 4.f, -0.3426f / 4.f},
            {0.1908f / 4.f, -1.2652f / 4.f, 1.8650f / 4.f, -0.3476f / 4.f},
            {0.2031f / 4.f, -1.3864f / 4.f, 1.9851f / 4.f, -0.3501f / 4.f},
        };
        const auto index = std::clamp(static_cast<int>(gamma * 10.0f + 0.5f), 10, 22) - 10;
        constexpr auto norm13 = static_cast<float>(static_cast<double>(0x10000) / (255 * 255) * 4);
        constexpr auto norm24 = static_cast<float>(static_cast<double>(0x100) / 255 * 4);
        return {norm13 * ratios[index][0], norm24 * ratios[index][1], norm13 * ratios[index][2],
                norm24 * ratios[index][3]};
    }

    [[nodiscard]] static std::uint8_t color_byte(float value) noexcept
    {
        if (value <= 0.0f)
        {
            return 0;
        }
        if (value >= 1.0f)
        {
            return 255;
        }
        return static_cast<std::uint8_t>(value * 255.0f + 0.5f);
    }

    [[nodiscard]] static cell_metrics measure_face(IDWriteFontFace &face, interop::dip size)
    {
        DWRITE_FONT_METRICS font_metrics{};
        face.GetMetrics(&font_metrics);
        const auto units_per_em = static_cast<float>(font_metrics.designUnitsPerEm);
        assert(units_per_em > 0.0f);

        cell_metrics metrics{};
        metrics.ascent = size * static_cast<float>(font_metrics.ascent) / units_per_em;
        metrics.descent = size * static_cast<float>(font_metrics.descent) / units_per_em;
        metrics.line_gap = size * static_cast<float>(font_metrics.lineGap) / units_per_em;

        const UINT32 sample = u'M';
        UINT16 glyph = 0;
        winrt::check_hresult(face.GetGlyphIndices(&sample, 1, &glyph));
        DWRITE_GLYPH_METRICS glyph_metrics{};
        winrt::check_hresult(face.GetDesignGlyphMetrics(&glyph, 1, &glyph_metrics, FALSE));
        metrics.advance = size * static_cast<float>(glyph_metrics.advanceWidth) / units_per_em;
        return metrics;
    }

    void rasterize_color_run(const DWRITE_GLYPH_RUN &run, float origin_x, float origin_y, std::uint32_t foreground)
    {
        winrt::com_ptr<IDWriteColorGlyphRunEnumerator> layers;
        const auto hr = factory6_->TranslateColorGlyphRun(origin_x, origin_y, &run, nullptr,
                                                          DWRITE_MEASURING_MODE_NATURAL, nullptr, 0, layers.put());
        if (hr == DWRITE_E_NOCOLOR)
        {
            rasterize_color_layer(run, origin_x, 0.0f, DWRITE_COLOR_F{1.0f, 1.0f, 1.0f, 1.0f},
                                  static_cast<UINT16>(0xFFFF), foreground);
            return;
        }
        winrt::check_hresult(hr);
        assert(layers != nullptr);

        BOOL has_run = FALSE;
        while (true)
        {
            winrt::check_hresult(layers->MoveNext(&has_run));
            if (!has_run)
            {
                break;
            }
            const DWRITE_COLOR_GLYPH_RUN *layer = nullptr;
            winrt::check_hresult(layers->GetCurrentRun(&layer));
            assert(layer != nullptr);
            rasterize_color_layer(layer->glyphRun, layer->baselineOriginX, 0.0f, layer->runColor, layer->paletteIndex,
                                  foreground);
        }
    }

    void rasterize_color_layer(const DWRITE_GLYPH_RUN &run, float origin_x, float origin_y, DWRITE_COLOR_F color,
                               UINT16 palette_index, std::uint32_t foreground)
    {
        assert(run.fontFace != nullptr);
        const auto render_mode = render_mode_for(*run.fontFace);
        winrt::com_ptr<IDWriteGlyphRunAnalysis> analysis;
        winrt::check_hresult(factory6_->CreateGlyphRunAnalysis(
            &run, nullptr, render_mode.rendering_mode, DWRITE_MEASURING_MODE_NATURAL, render_mode.grid_fit_mode,
            DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE, origin_x, origin_y, analysis.put()));

        RECT bounds{};
        winrt::check_hresult(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &bounds));
        if (bounds.right <= bounds.left || bounds.bottom <= bounds.top)
        {
            return;
        }

        const auto width = static_cast<std::size_t>(bounds.right - bounds.left);
        const auto height = static_cast<std::size_t>(bounds.bottom - bounds.top);
        assert(width <= static_cast<std::size_t>(std::numeric_limits<interop::glyph_dimension>::max()));
        assert(height <= static_cast<std::size_t>(std::numeric_limits<interop::glyph_dimension>::max()));
        assert(bounds.left >= std::numeric_limits<interop::glyph_dimension>::min() &&
               bounds.left <= std::numeric_limits<interop::glyph_dimension>::max());
        assert(bounds.top >= std::numeric_limits<interop::glyph_dimension>::min() &&
               bounds.top <= std::numeric_limits<interop::glyph_dimension>::max());
        const auto layer_size = width * height;
        assert(layer_size <= std::numeric_limits<interop::element_count>::max());
        const auto offset = color_alpha_storage_.size();
        assert(offset <= std::numeric_limits<interop::element_count>::max());
        assert(offset + layer_size <= std::numeric_limits<interop::element_count>::max());
        color_alpha_storage_.resize(offset + layer_size);
        winrt::check_hresult(analysis->CreateAlphaTexture(DWRITE_TEXTURE_ALIASED_1x1, &bounds,
                                                          color_alpha_storage_.data() + offset,
                                                          static_cast<UINT32>(layer_size)));

        const auto kind = palette_index != 0xFFFF ? glyph_color_kind::color : glyph_color_kind::monochrome;
        const auto alpha_scale = kind == glyph_color_kind::color ? color_byte(color.a) : std::uint8_t{255};

        color_layers_.push_back(color_layer{
            .offset = static_cast<interop::element_count>(offset),
            .size = static_cast<interop::element_count>(layer_size),
            .rgb = kind == glyph_color_kind::color ? (static_cast<std::uint32_t>(color_byte(color.r)) << 16 |
                                                      static_cast<std::uint32_t>(color_byte(color.g)) << 8 |
                                                      static_cast<std::uint32_t>(color_byte(color.b)))
                                                   : foreground,
            .width = static_cast<interop::glyph_dimension>(width),
            .height = static_cast<interop::glyph_dimension>(height),
            .left = static_cast<interop::glyph_dimension>(bounds.left),
            .top = static_cast<interop::glyph_dimension>(bounds.top),
            .alpha_scale = alpha_scale,
            .kind = kind,
        });
    }

    struct glyph_render_mode
    {
        // Keep MODE1: high-DPI recommendations may be
        // NATURAL_SYMMETRIC_DOWNSAMPLED (7), which only the IDWriteFactory3
        // CreateGlyphRunAnalysis overload accepts.
        DWRITE_RENDERING_MODE1 rendering_mode;
        DWRITE_GRID_FIT_MODE grid_fit_mode;
    };

    struct face_mode_entry
    {
        winrt::com_ptr<IDWriteFontFace> face;
        glyph_render_mode mode;
        DWRITE_GLYPH_IMAGE_FORMATS image_formats{};
        bool image_formats_loaded{};
    };

    // DWrite's recommended rendering mode and grid-fit for the physical pixel
    // font size. For Cascadia at 16px this is NATURAL_SYMMETRIC +
    // GRID_FIT_ENABLED. The recommendation depends on face and size, so it is
    // cached per face and cleared whenever the size changes.
    [[nodiscard]] face_mode_entry &ensure_face_mode_entry(IDWriteFontFace &face)
    {
        for (auto &entry : face_modes_)
        {
            if (entry.face.get() == &face)
            {
                return entry;
            }
        }
        winrt::com_ptr<IDWriteFontFace3> face3;
        winrt::check_hresult(face.QueryInterface(__uuidof(IDWriteFontFace3), face3.put_void()));
        DWRITE_RENDERING_MODE1 recommended = DWRITE_RENDERING_MODE1_DEFAULT;
        DWRITE_GRID_FIT_MODE grid_fit = DWRITE_GRID_FIT_MODE_DEFAULT;
        const auto dpi = static_cast<float>(dpi_);
        winrt::check_hresult(face3->GetRecommendedRenderingMode(
            config_.font.size, dpi, dpi, nullptr, FALSE, DWRITE_OUTLINE_THRESHOLD_ANTIALIASED,
            DWRITE_MEASURING_MODE_NATURAL, rendering_params_.get(), &recommended, &grid_fit));
        face_mode_entry entry{};
        entry.face.copy_from(&face);
        entry.mode = glyph_render_mode{recommended, grid_fit};
        face_modes_.push_back(std::move(entry));
        return face_modes_.back();
    }

    [[nodiscard]] glyph_render_mode render_mode_for(IDWriteFontFace &face)
    {
        return ensure_face_mode_entry(face).mode;
    }

    void load_image_formats(face_mode_entry &entry)
    {
        if (entry.image_formats_loaded)
        {
            return;
        }
        winrt::com_ptr<IDWriteFontFace4> face4;
        winrt::check_hresult(entry.face->QueryInterface(__uuidof(IDWriteFontFace4), face4.put_void()));
        entry.image_formats = face4->GetGlyphImageFormats();
        entry.image_formats_loaded = true;
    }

    [[nodiscard]] DWRITE_GLYPH_IMAGE_FORMATS face_image_formats(IDWriteFontFace &face)
    {
        auto &entry = ensure_face_mode_entry(face);
        load_image_formats(entry);
        return entry.image_formats;
    }

    [[nodiscard]] bool glyph_run_has_color(const DWRITE_GLYPH_RUN &run)
    {
        assert(run.fontFace != nullptr);
        assert(run.glyphIndices != nullptr);
        assert(run.glyphCount != 0);

        static constexpr std::uint32_t color_format_mask =
            static_cast<std::uint32_t>(DWRITE_GLYPH_IMAGE_FORMATS_COLR) |
            static_cast<std::uint32_t>(DWRITE_GLYPH_IMAGE_FORMATS_SVG) |
            static_cast<std::uint32_t>(DWRITE_GLYPH_IMAGE_FORMATS_PNG) |
            static_cast<std::uint32_t>(DWRITE_GLYPH_IMAGE_FORMATS_JPEG) |
            static_cast<std::uint32_t>(DWRITE_GLYPH_IMAGE_FORMATS_TIFF) |
            static_cast<std::uint32_t>(DWRITE_GLYPH_IMAGE_FORMATS_PREMULTIPLIED_B8G8R8A8) |
            static_cast<std::uint32_t>(DWRITE_GLYPH_IMAGE_FORMATS_COLR_PAINT_TREE);

        const auto face_formats = face_image_formats(*run.fontFace);
        if ((static_cast<std::uint32_t>(face_formats) & color_format_mask) == 0)
        {
            return false;
        }

        // TranslateColorGlyphRun is DWrite's authoritative color-run test. The
        // face-level image-format check above keeps ordinary monochrome fonts
        // out of this call; per-glyph image formats are not reliable for every
        // COLR implementation and are unnecessary here.
        winrt::com_ptr<IDWriteColorGlyphRunEnumerator> layers;
        const auto hr = factory6_->TranslateColorGlyphRun(0.0f, 0.0f, &run, nullptr, DWRITE_MEASURING_MODE_NATURAL,
                                                          nullptr, 0, layers.put());
        if (hr == DWRITE_E_NOCOLOR)
        {
            return false;
        }
        winrt::check_hresult(hr);
        return layers != nullptr;
    }

    [[nodiscard]] cell_window find_cell_window(const DWRITE_GLYPH_RUN_DESCRIPTION &description) const
    {
        const auto text_begin = static_cast<std::uint64_t>(description.textPosition);
        const auto text_end = text_begin + description.stringLength;
        auto first =
            std::lower_bound(cell_spans_.begin(), cell_spans_.end(), text_begin,
                             [](const text_cell_span &cell, std::uint64_t value) { return cell.text_offset < value; });
        const auto last =
            std::lower_bound(cell_spans_.begin(), cell_spans_.end(), text_end,
                             [](const text_cell_span &cell, std::uint64_t value) { return cell.text_offset < value; });
        if (first != cell_spans_.begin())
        {
            const auto previous = first - 1;
            if (static_cast<std::uint64_t>(previous->text_offset) + previous->text_length > text_begin)
            {
                first = previous;
            }
        }
        assert(first != last);
        return cell_window{static_cast<std::size_t>(first - cell_spans_.begin()),
                           static_cast<std::size_t>(last - cell_spans_.begin())};
    }

    void compute_glyph_lefts(const DWRITE_GLYPH_RUN &run, float baseline_x)
    {
        assert(run.glyphAdvances != nullptr);
        const auto glyph_count = run.glyphCount;
        const auto rtl = (run.bidiLevel & 1u) != 0;
        glyph_left_.resize(glyph_count);
        float prefix = 0.0f;
        for (std::uint32_t glyph = 0; glyph < glyph_count; ++glyph)
        {
            const auto offset = run.glyphOffsets != nullptr ? run.glyphOffsets[glyph].advanceOffset : 0.0f;
            const auto advance = run.glyphAdvances[glyph];
            glyph_left_[glyph] = rtl ? baseline_x - (prefix + advance) - offset : baseline_x + prefix + offset;
            prefix += advance;
        }
    }

    [[nodiscard]] std::pair<float, float> glyph_metrics_of_range(std::uint32_t begin, std::uint32_t end,
                                                                 const float *advances) const
    {
        assert(begin < end);
        assert(end <= glyph_left_.size());
        assert(advances != nullptr);
        auto left = glyph_left_[begin];
        auto advance = advances[begin];
        for (auto glyph = begin + 1; glyph < end; ++glyph)
        {
            left = std::min(left, glyph_left_[glyph]);
            advance += advances[glyph];
        }
        return {left, advance};
    }

    void build_glyph_units(cell_window window, const DWRITE_GLYPH_RUN &run,
                           const DWRITE_GLYPH_RUN_DESCRIPTION &description)
    {
        assert(window.begin <= window.end);
        assert(window.begin != window.end);
        const auto covered = window.end - window.begin;
        const auto glyph_count = run.glyphCount;
        assert(covered != 0);
        assert(description.clusterMap != nullptr || glyph_count == description.stringLength);

        cell_glyph_starts_.resize(covered);
        start_flags_.assign(glyph_count, 0);
        const auto text_begin = static_cast<std::uint64_t>(description.textPosition);
        const auto text_end = text_begin + description.stringLength;
        for (std::size_t index = 0; index < covered; ++index)
        {
            const auto &cell = cell_spans_[window.begin + index];
            assert(cell.text_offset < text_end);
            assert(static_cast<std::uint64_t>(cell.text_offset) + cell.text_length > text_begin);
            assert(cell.column_width() == 1 || cell.column_width() == 2);
            assert(cell.text_length != 0);

            std::uint32_t glyph_start = 0;
            const auto cluster_offset = std::max(static_cast<std::uint64_t>(cell.text_offset), text_begin);
            const auto local = cluster_offset - text_begin;
            assert(local < description.stringLength);
            if (description.clusterMap != nullptr)
            {
                glyph_start = description.clusterMap[local];
                assert(glyph_start < glyph_count);
            }
            else
            {
                assert(cell.text_length == 1);
                glyph_start = static_cast<std::uint32_t>(local);
                assert(glyph_start < glyph_count);
            }
            cell_glyph_starts_[index] = glyph_start;
            start_flags_[glyph_start] = 1;
        }

        next_start_.resize(glyph_count);
        std::uint32_t next = glyph_count;
        for (std::uint32_t glyph = glyph_count; glyph-- > 0;)
        {
            if (start_flags_[glyph] != 0)
            {
                next_start_[glyph] = next;
                next = glyph;
            }
            else
            {
                next_start_[glyph] = next;
            }
        }

        units_.clear();
        units_.reserve(covered);
        bool active = false;
        pending_glyph_unit unit{};
        for (std::size_t index = 0; index < covered; ++index)
        {
            const auto &cell = cell_spans_[window.begin + index];
            const auto glyph_start = cell_glyph_starts_[index];
            const auto cell_max = static_cast<std::uint32_t>(cell.column) + cell.column_width() - 1;
            if (active && unit.glyph_begin == glyph_start)
            {
                unit.cell_end = static_cast<std::uint32_t>(window.begin + index + 1);
                unit.min_column = std::min(unit.min_column, static_cast<std::uint32_t>(cell.column));
                unit.max_column = std::max(unit.max_column, cell_max);
                unit.complex = unit.complex || cell.complex();
                unit.whitespace = unit.whitespace && cell.whitespace();
            }
            else
            {
                if (active)
                {
                    unit.glyph_end = next_start_[unit.glyph_begin];
                    const auto [left, advance] =
                        glyph_metrics_of_range(unit.glyph_begin, unit.glyph_end, run.glyphAdvances);
                    unit.natural_left = left;
                    unit.natural_advance = advance;
                    units_.push_back(unit);
                }
                active = true;
                unit = pending_glyph_unit{};
                unit.cell_begin = static_cast<std::uint32_t>(window.begin + index);
                unit.cell_end = static_cast<std::uint32_t>(window.begin + index + 1);
                unit.glyph_begin = glyph_start;
                unit.min_column = cell.column;
                unit.max_column = cell_max;
                unit.complex = cell.complex();
                unit.whitespace = cell.whitespace();
            }
        }
        if (active)
        {
            unit.glyph_end = next_start_[unit.glyph_begin];
            const auto [left, advance] = glyph_metrics_of_range(unit.glyph_begin, unit.glyph_end, run.glyphAdvances);
            unit.natural_left = left;
            unit.natural_advance = advance;
            units_.push_back(unit);
        }
    }

    void build_pending_groups(pending_glyph_run &pending, const DWRITE_GLYPH_RUN &run,
                              const DWRITE_GLYPH_RUN_DESCRIPTION &description, cell_window window, float baseline_x)
    {
        compute_glyph_lefts(run, baseline_x);
        build_glyph_units(window, run, description);
        pending.ranges.clear();
        pending.groups.clear();
        pending.ranges.reserve(units_.size());
        pending.groups.reserve(units_.size());

        const auto adjacent = [](std::uint32_t a_min, std::uint32_t a_max, std::uint32_t b_min, std::uint32_t b_max) {
            return a_max + 1 == b_min || b_max + 1 == a_min;
        };

        bool group_active = false;
        bool group_complex = false;
        std::uint32_t group_min = 0;
        std::uint32_t group_max = 0;
        pending_glyph_group group{};

        const auto finish_group = [&]() {
            if (!group_active)
            {
                return;
            }
            group.range_end = static_cast<std::uint32_t>(pending.ranges.size());
            pending.groups.push_back(group);
            group_active = false;
        };

        for (const auto &unit : units_)
        {
            if (unit.whitespace)
            {
                finish_group();
                continue;
            }
            if (unit.complex && group_active && group_complex &&
                adjacent(group_min, group_max, unit.min_column, unit.max_column))
            {
                assert(group.cell_end == unit.cell_begin);
                group.cell_end = unit.cell_end;
                group.natural_left = std::min(group.natural_left, unit.natural_left);
                group.natural_advance += unit.natural_advance;
                group_min = std::min(group_min, unit.min_column);
                group_max = std::max(group_max, unit.max_column);
                pending.ranges.push_back(pending_glyph_range{unit.glyph_begin, unit.glyph_end});
            }
            else
            {
                finish_group();
                group_active = true;
                group_complex = unit.complex;
                group = pending_glyph_group{};
                group.cell_begin = unit.cell_begin;
                group.cell_end = unit.cell_end;
                group.range_begin = static_cast<std::uint32_t>(pending.ranges.size());
                group.natural_left = unit.natural_left;
                group.natural_advance = unit.natural_advance;
                pending.ranges.push_back(pending_glyph_range{unit.glyph_begin, unit.glyph_end});
                group_min = unit.min_column;
                group_max = unit.max_column;
            }
        }
        finish_group();
    }

    void collect_glyph_run(const DWRITE_GLYPH_RUN &run, const DWRITE_GLYPH_RUN_DESCRIPTION &description,
                           float baseline_x, float baseline_y, std::uint32_t color, bool color_glyphs)
    {
        assert(run.fontFace != nullptr);
        assert(run.glyphCount != 0);
        assert(run.glyphIndices != nullptr);
        assert(run.glyphAdvances != nullptr);
        assert(description.stringLength != 0);
        assert(run.bidiLevel <= std::numeric_limits<std::uint8_t>::max());
        const auto window = find_cell_window(description);
        const auto text_begin = static_cast<std::uint64_t>(description.textPosition);
        const auto text_end = text_begin + description.stringLength;
        const auto bidi_level = static_cast<std::uint8_t>(run.bidiLevel);
        for (auto index = window.begin; index < window.end; ++index)
        {
            const auto &cell = cell_spans_[index];
            const auto cell_end = static_cast<std::uint64_t>(cell.text_offset) + cell.text_length;
            auto split = static_cast<std::uint64_t>(cell.text_offset) < text_begin || cell_end > text_end;
            if (cell_level_seen_[index] == 0)
            {
                cell_levels_[index] = bidi_level;
                ++cell_level_seen_count_;
            }
            else
            {
                assert(cell_levels_[index] == bidi_level);
                split = true;
            }
            assert(cell_level_seen_[index] < std::numeric_limits<std::uint8_t>::max());
            ++cell_level_seen_[index];
            if (split)
            {
                cell_split_[index] = 1;
            }
        }

        pending_runs_.emplace_back();
        auto &pending = pending_runs_.back();
        pending.font_face.copy_from(run.fontFace);
        pending.font_em_size = run.fontEmSize;
        pending.baseline_x = baseline_x;
        pending.baseline_y = baseline_y;
        pending.color = color;
        pending.bidi_level = run.bidiLevel;
        pending.cell_begin = static_cast<std::uint32_t>(window.begin);
        pending.cell_end = static_cast<std::uint32_t>(window.end);
        pending.sideways = run.isSideways != FALSE;
        pending.color_glyphs = color_glyphs;
        const auto glyph_count = run.glyphCount;
        pending.glyph_indices.assign(run.glyphIndices, run.glyphIndices + glyph_count);
        pending.glyph_advances.assign(run.glyphAdvances, run.glyphAdvances + glyph_count);
        pending.glyph_offsets.resize(glyph_count);
        for (std::uint32_t glyph = 0; glyph < glyph_count; ++glyph)
        {
            pending.glyph_offsets[glyph] =
                run.glyphOffsets != nullptr ? run.glyphOffsets[glyph] : DWRITE_GLYPH_OFFSET{};
        }
        build_pending_groups(pending, run, description, window, baseline_x);
    }

    void compute_cell_visual_columns()
    {
        const auto count = cell_spans_.size();
        cell_visual_order_.resize(count);
        for (std::size_t index = 0; index < count; ++index)
        {
            cell_visual_order_[index] = static_cast<std::uint32_t>(index);
        }

        std::uint8_t max_level = 0;
        bool has_odd_level = false;
        for (std::size_t index = 0; index < count; ++index)
        {
            const auto level = cell_levels_[index];
            max_level = std::max(max_level, level);
            has_odd_level = has_odd_level || (level & 1u) != 0;
        }
        if (has_odd_level)
        {
            for (auto level = static_cast<int>(max_level); level >= 1; --level)
            {
                std::size_t begin = 0;
                while (begin < count)
                {
                    while (begin < count && cell_levels_[cell_visual_order_[begin]] < level)
                    {
                        ++begin;
                    }
                    auto end = begin;
                    while (end < count && cell_levels_[cell_visual_order_[end]] >= level)
                    {
                        ++end;
                    }
                    if (end - begin > 1)
                    {
                        std::reverse(cell_visual_order_.begin() + begin, cell_visual_order_.begin() + end);
                    }
                    begin = end;
                }
            }
        }

        cell_visual_columns_.resize(count);
        std::uint32_t column = 0;
        for (const auto index : cell_visual_order_)
        {
            cell_visual_columns_[index] = column;
            column += cell_spans_[index].column_width();
        }
    }

    [[nodiscard]] bool pending_run_has_split_cells(const pending_glyph_run &pending) const
    {
        assert(pending.cell_begin <= pending.cell_end);
        assert(pending.cell_end <= cell_spans_.size());
        for (auto cell = pending.cell_begin; cell < pending.cell_end; ++cell)
        {
            if (cell_split_[cell] != 0)
            {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] float group_cell_width(const pending_glyph_group &group) const
    {
        assert(group.cell_begin < group.cell_end);
        assert(group.cell_end <= cell_spans_.size());
        std::uint32_t width = 0;
        for (auto cell = group.cell_begin; cell < group.cell_end; ++cell)
        {
            width += cell_spans_[cell].column_width();
        }
        assert(width != 0);
        return static_cast<float>(width) * metrics_.advance;
    }

    [[nodiscard]] float pending_run_scale(const pending_glyph_run &pending) const
    {
        if (pending_run_has_split_cells(pending))
        {
            return 1.0f;
        }

        auto scale = 1.0f;
        for (const auto &group : pending.groups)
        {
            if (group.natural_advance <= 0.0f)
            {
                continue;
            }
            const auto cell_width = group_cell_width(group);
            assert(cell_width > 0.0f);
            scale = std::min(scale, cell_width / group.natural_advance);
        }
        assert(scale > 0.0f);
        return scale;
    }

    void scale_pending_run(pending_glyph_run &pending, float scale)
    {
        assert(scale > 0.0f && scale <= 1.0f);
        if (scale == 1.0f)
        {
            return;
        }

        pending.font_em_size *= scale;
        for (auto &advance : pending.glyph_advances)
        {
            advance *= scale;
        }
        for (auto &offset : pending.glyph_offsets)
        {
            offset.advanceOffset *= scale;
            offset.ascenderOffset *= scale;
        }
        for (auto &group : pending.groups)
        {
            group.natural_left = pending.baseline_x + (group.natural_left - pending.baseline_x) * scale;
        }
    }

    void rasterize_pending_run(const pending_glyph_run &pending)
    {
        DWRITE_GLYPH_RUN run{};
        run.fontFace = pending.font_face.get();
        run.fontEmSize = pending.font_em_size;
        run.glyphCount = static_cast<UINT32>(pending.glyph_indices.size());
        run.glyphIndices = pending.glyph_indices.data();
        run.glyphAdvances = pending.glyph_advances.data();
        run.glyphOffsets = pending.glyph_offsets.data();
        run.isSideways = pending.sideways ? TRUE : FALSE;
        run.bidiLevel = pending.bidi_level;
        if (pending.color_glyphs)
        {
            rasterize_color_run(run, pending.baseline_x, pending.baseline_y, pending.color);
        }
        else
        {
            rasterize_run(run, pending.baseline_x, 0.0f, pending.color);
        }
    }

    void finish_glyph_alignment()
    {
        assert(cell_level_seen_count_ == cell_spans_.size());
        compute_cell_visual_columns();
        const auto advance_scale = static_cast<float>(metrics_.advance);
        for (auto &pending : pending_runs_)
        {
            const auto scale = pending_run_scale(pending);
            scale_pending_run(pending, scale);
            const auto rtl = (pending.bidi_level & 1u) != 0;
            for (const auto &group : pending.groups)
            {
                assert(group.cell_begin < group.cell_end);
                assert(group.cell_end <= cell_spans_.size());
                auto visual_anchor = std::numeric_limits<std::uint32_t>::max();
                bool split = false;
                for (auto cell = group.cell_begin; cell < group.cell_end; ++cell)
                {
                    visual_anchor = std::min(visual_anchor, cell_visual_columns_[cell]);
                    split = split || cell_split_[cell] != 0;
                }
                if (split)
                {
                    // A cell spread across DWrite glyph runs keeps the glyph
                    // run's natural positioning. The whole group is kept
                    // natural so one cluster's glyphs are never separated.
                    continue;
                }
                const auto target = static_cast<float>(visual_anchor) * advance_scale;
                const auto delta = target - group.natural_left;
                for (auto range_index = group.range_begin; range_index < group.range_end; ++range_index)
                {
                    assert(range_index < pending.ranges.size());
                    const auto &range = pending.ranges[range_index];
                    assert(range.begin < range.end);
                    assert(range.end <= pending.glyph_offsets.size());
                    for (auto glyph = range.begin; glyph < range.end; ++glyph)
                    {
                        pending.glyph_offsets[glyph].advanceOffset += rtl ? -delta : delta;
                    }
                }
            }
            rasterize_pending_run(pending);
        }
        pending_runs_.clear();
        units_.clear();
    }

    void begin_glyph_alignment()
    {
        pending_runs_.clear();
        units_.clear();
        cell_levels_.assign(cell_spans_.size(), 0);
        cell_level_seen_.assign(cell_spans_.size(), 0);
        cell_split_.assign(cell_spans_.size(), 0);
        cell_visual_columns_.resize(cell_spans_.size());
        cell_visual_order_.clear();
        cell_level_seen_count_ = 0;
    }

    void rasterize_run(const DWRITE_GLYPH_RUN &run, float origin_x = 0.0f, float origin_y = 0.0f,
                       std::uint32_t color = no_glyph_color)
    {
        assert(run.fontFace != nullptr);
        const auto render_mode = render_mode_for(*run.fontFace);
        winrt::com_ptr<IDWriteGlyphRunAnalysis> analysis;
        winrt::check_hresult(factory6_->CreateGlyphRunAnalysis(
            &run, nullptr, render_mode.rendering_mode, DWRITE_MEASURING_MODE_NATURAL, render_mode.grid_fit_mode,
            DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE, origin_x, origin_y, analysis.put()));

        RECT bounds{};
        winrt::check_hresult(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &bounds));
        if (bounds.right <= bounds.left || bounds.bottom <= bounds.top)
        {
            return;
        }

        const auto width = static_cast<std::size_t>(bounds.right - bounds.left);
        const auto height = static_cast<std::size_t>(bounds.bottom - bounds.top);
        assert(width <= static_cast<std::size_t>(std::numeric_limits<interop::glyph_dimension>::max()));
        assert(height <= static_cast<std::size_t>(std::numeric_limits<interop::glyph_dimension>::max()));
        assert(bounds.left >= std::numeric_limits<interop::glyph_dimension>::min() &&
               bounds.left <= std::numeric_limits<interop::glyph_dimension>::max());
        assert(bounds.top >= std::numeric_limits<interop::glyph_dimension>::min() &&
               bounds.top <= std::numeric_limits<interop::glyph_dimension>::max());
        assert(width * height <= std::numeric_limits<interop::element_count>::max());
        const auto offset = alpha_storage_.size();
        assert(offset <= std::numeric_limits<interop::element_count>::max());
        assert(offset + width * height <= std::numeric_limits<interop::element_count>::max());
        alpha_storage_.resize(offset + width * height);
        winrt::check_hresult(analysis->CreateAlphaTexture(
            DWRITE_TEXTURE_ALIASED_1x1, &bounds, alpha_storage_.data() + offset, static_cast<UINT32>(width * height)));

        regions_.push_back(glyph_region{
            .width = static_cast<interop::glyph_dimension>(width),
            .height = static_cast<interop::glyph_dimension>(height),
            .left = static_cast<interop::glyph_dimension>(bounds.left),
            .top = static_cast<interop::glyph_dimension>(bounds.top),
            .offset = static_cast<interop::element_count>(offset),
            .size = static_cast<interop::element_count>(width * height),
            .color = color,
            .standard_font = run.fontFace == base_face_.get(),
        });
    }

    // Config is the single source for fallback list, locale, axes and size.
    // Everything copied below is either runtime state or an engine cache.
    const config::corehost_config &config_;
    // Engine-lifetime DWrite objects. Layouts, glyph-run analyses, color
    // enumerators and drawing effects are per-operation objects and are not
    // retained across rasterization calls.
    winrt::com_ptr<IDWriteFactory6> factory6_;
    winrt::com_ptr<IDWriteFontCollection2> collection_;
    winrt::com_ptr<IDWriteFontFallback> fallback_;
    winrt::com_ptr<IDWriteFontFace> base_face_;
    std::vector<face_mode_entry> face_modes_;
    std::array<font_style_format, 4> style_formats_;
    winrt::com_ptr<IDWriteRenderingParams1> rendering_params_;
    // The callbacks are stateless; the layouts only need the renderer during
    // their synchronous Draw call, so the same instances can be reused.
    winrt::com_ptr<run_renderer> mono_renderer_;
    winrt::com_ptr<run_renderer> color_renderer_;
    interop::render grayscale_enhanced_contrast_{};
    std::array<interop::render, 4> gamma_ratios_{};
    std::uint32_t dpi_{interop::reference_dpi};
    cell_metrics metrics_{};

    // Borrowed for the duration of one layout Draw call. Alignment scratch is
    // reused across glyph runs and never becomes persistent per-glyph state.
    std::span<const text_cell_span> cell_spans_;
    bool detect_color_{};
    bool color_glyphs_{};
    std::vector<float> glyph_left_;
    std::vector<std::uint32_t> cell_glyph_starts_;
    std::vector<std::uint8_t> start_flags_;
    std::vector<std::uint32_t> next_start_;
    std::vector<pending_glyph_unit> units_;
    std::vector<pending_glyph_run> pending_runs_;
    std::vector<std::uint8_t> cell_levels_;
    std::vector<std::uint8_t> cell_level_seen_;
    std::vector<std::uint8_t> cell_split_;
    std::vector<std::uint32_t> cell_visual_columns_;
    std::vector<std::uint32_t> cell_visual_order_;
    std::size_t cell_level_seen_count_{};

    std::vector<glyph_region> regions_;
    std::vector<std::uint8_t> alpha_storage_;
    std::vector<color_layer> color_layers_;
    std::vector<std::uint8_t> color_alpha_storage_;
};

} // namespace corehost::uitext

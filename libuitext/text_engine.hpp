#pragma once

#include "libconfig/font_types.hpp"
#include "atlas_region.hpp"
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
    void configure(IDWriteFactory6 *factory, IDWriteFontCollection2 *collection, IDWriteFontFallback *fallback,
                   const config::font_fallback &family, const std::array<config::font_axis, 5> &axes,
                   const std::u16string &locale_name, interop::dip pixel_size)
    {
        format_ = create_format(factory, collection, fallback, family, axes, locale_name, pixel_size);
    }

    [[nodiscard]] IDWriteTextFormat *format() const noexcept
    {
        assert(format_ != nullptr);
        return format_.get();
    }

  private:
    [[nodiscard]] static winrt::com_ptr<IDWriteTextFormat3> create_format(
        IDWriteFactory6 *factory, IDWriteFontCollection2 *collection, IDWriteFontFallback *fallback,
        const config::font_fallback &family, const std::array<config::font_axis, 5> &axes,
        const std::u16string &locale_name, interop::dip pixel_size)
    {
        static_assert(sizeof(config::font_axis) == sizeof(DWRITE_FONT_AXIS_VALUE));
        const auto dwrite_axes = std::bit_cast<std::array<DWRITE_FONT_AXIS_VALUE, 5>>(axes);
        winrt::com_ptr<IDWriteTextFormat3> format;
        winrt::check_hresult(
            factory->CreateTextFormat(reinterpret_cast<const wchar_t *>(family.family.c_str()), collection,
                                      dwrite_axes.data(), static_cast<UINT32>(dwrite_axes.size()), pixel_size,
                                      reinterpret_cast<const wchar_t *>(locale_name.c_str()), format.put()));
        winrt::check_hresult(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
        winrt::check_hresult(format->SetFontFallback(fallback));
        return format;
    }

    winrt::com_ptr<IDWriteTextFormat3> format_;
};

// Header-only DirectWrite text layout and glyph-run rasterization.
//
// The family list is registered as DirectWrite's fallback chain, followed by
// the system fallback. IDWriteTextLayout then selects fonts and shapes the
// text. This code never probes fonts or characters itself.
//
// CJK fallback sizing is deliberately unresolved. Ghostty measures the
// ideograph advance ("水") per face and scales fallback font sizes to match
// the primary face's 2-cell ideograph width. Windows Terminal instead keeps
// the fallback glyph size and forces the shaped advance to 2 cells. The
// current implementation does neither; see doc/window/0009-cjk-font-metrics.md.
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

    void rasterize(std::u16string_view text, std::vector<glyph_bitmap> &out, font_style style = font_style::regular,
                   std::span<const text_color_span> colors = {})
    {
        const auto italic = font_style_italic(style);
        out.clear();
        regions_.clear();
        alpha_storage_.clear();

        assert(!text.empty());

        winrt::com_ptr<IDWriteTextLayout> layout;
        winrt::check_hresult(factory6_->CreateTextLayout(reinterpret_cast<const WCHAR *>(text.data()),
                                                         static_cast<UINT32>(text.size()), style_format(style).format(),
                                                         100000.0f, 100000.0f, layout.put()));
        if (italic)
        {
            winrt::check_hresult(layout->SetFontStyle(DWRITE_FONT_STYLE_OBLIQUE,
                                                      DWRITE_TEXT_RANGE{0, static_cast<UINT32>(text.size())}));
        }

        for (const auto &span : colors)
        {
            assert(span.length != 0);
            assert(span.offset + span.length <= text.size());
            set_drawing_effect(layout.get(), DWRITE_TEXT_RANGE{span.offset, span.length}, span.color);
        }

        winrt::check_hresult(layout->Draw(nullptr, mono_renderer_.get(), 0.0f, 0.0f));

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
    }

    void rasterize_color(std::u16string_view text, std::vector<color_glyph_bitmap> &out,
                         std::span<const text_color_span> colors, std::uint32_t foreground)
    {
        out.clear();
        color_layers_.clear();
        color_alpha_storage_.clear();

        assert(!text.empty());
        assert(foreground != no_glyph_color);

        winrt::com_ptr<IDWriteTextLayout> layout;
        winrt::check_hresult(factory6_->CreateTextLayout(
            reinterpret_cast<const WCHAR *>(text.data()), static_cast<UINT32>(text.size()),
            style_format(font_style::regular).format(), 100000.0f, 100000.0f, layout.put()));

        set_drawing_effect(layout.get(), DWRITE_TEXT_RANGE{0, static_cast<UINT32>(text.size())}, foreground);
        for (const auto &span : colors)
        {
            assert(span.length != 0);
            assert(span.offset + span.length <= text.size());
            set_drawing_effect(layout.get(), DWRITE_TEXT_RANGE{span.offset, span.length}, span.color);
        }

        winrt::check_hresult(layout->Draw(nullptr, color_renderer_.get(), 0.0f, 0.0f));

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
    }

  private:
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
                             const DWRITE_GLYPH_RUN *glyph_run, const DWRITE_GLYPH_RUN_DESCRIPTION *,
                             IUnknown *drawing_effect_object) noexcept
        {
            if (glyph_run != nullptr && glyph_run->glyphCount != 0)
            {
                auto color = no_glyph_color;
                if (drawing_effect_object != nullptr)
                {
                    color = static_cast<drawing_effect *>(drawing_effect_object)->color();
                }
                if (color_mode_)
                {
                    owner_.rasterize_color_run(*glyph_run, baseline_x, baseline_y, color);
                }
                else
                {
                    owner_.rasterize_run(*glyph_run, baseline_x, 0.0f, color);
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
    static void set_drawing_effect(IDWriteTextLayout *layout, DWRITE_TEXT_RANGE range, std::uint32_t color)
    {
        auto effect = winrt::make_self<drawing_effect>(color);
        winrt::check_hresult(layout->SetDrawingEffect(effect.get(), range));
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
                style_formats_[style_index].configure(factory6_.get(), collection_.get(), fallback_.get(), family,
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
            return measure_face(base_face.get(), pixel_size());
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

    [[nodiscard]] static cell_metrics measure_face(IDWriteFontFace *face, interop::dip size)
    {
        DWRITE_FONT_METRICS font_metrics{};
        face->GetMetrics(&font_metrics);
        const auto units_per_em = static_cast<float>(font_metrics.designUnitsPerEm);
        assert(units_per_em > 0.0f);

        cell_metrics metrics{};
        metrics.ascent = size * static_cast<float>(font_metrics.ascent) / units_per_em;
        metrics.descent = size * static_cast<float>(font_metrics.descent) / units_per_em;
        metrics.line_gap = size * static_cast<float>(font_metrics.lineGap) / units_per_em;

        const UINT32 sample = u'M';
        UINT16 glyph = 0;
        winrt::check_hresult(face->GetGlyphIndices(&sample, 1, &glyph));
        DWRITE_GLYPH_METRICS glyph_metrics{};
        winrt::check_hresult(face->GetDesignGlyphMetrics(&glyph, 1, &glyph_metrics, FALSE));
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
        const auto render_mode = render_mode_for(run.fontFace);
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
    };

    // DWrite's recommended rendering mode and grid-fit for the physical pixel
    // font size. For Cascadia at 16px this is NATURAL_SYMMETRIC +
    // GRID_FIT_ENABLED. The recommendation depends on face and size, so it is
    // cached per face and cleared whenever the size changes.
    [[nodiscard]] glyph_render_mode render_mode_for(IDWriteFontFace *face)
    {
        for (const auto &entry : face_modes_)
        {
            if (entry.face.get() == face)
            {
                return entry.mode;
            }
        }
        winrt::com_ptr<IDWriteFontFace3> face3;
        winrt::check_hresult(face->QueryInterface(__uuidof(IDWriteFontFace3), face3.put_void()));
        DWRITE_RENDERING_MODE1 recommended = DWRITE_RENDERING_MODE1_DEFAULT;
        DWRITE_GRID_FIT_MODE grid_fit = DWRITE_GRID_FIT_MODE_DEFAULT;
        const auto dpi = static_cast<float>(dpi_);
        winrt::check_hresult(face3->GetRecommendedRenderingMode(
            config_.font.size, dpi, dpi, nullptr, FALSE, DWRITE_OUTLINE_THRESHOLD_ANTIALIASED,
            DWRITE_MEASURING_MODE_NATURAL, rendering_params_.get(), &recommended, &grid_fit));
        const glyph_render_mode mode{recommended, grid_fit};
        face_mode_entry entry{};
        entry.face.copy_from(face);
        entry.mode = mode;
        face_modes_.push_back(std::move(entry));
        return mode;
    }

    void rasterize_run(const DWRITE_GLYPH_RUN &run, float origin_x = 0.0f, float origin_y = 0.0f,
                       std::uint32_t color = no_glyph_color)
    {
        const auto render_mode = render_mode_for(run.fontFace);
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

    std::vector<glyph_region> regions_;
    std::vector<std::uint8_t> alpha_storage_;
    std::vector<color_layer> color_layers_;
    std::vector<std::uint8_t> color_alpha_storage_;
};

} // namespace corehost::uitext

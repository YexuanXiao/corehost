#pragma once

#include "libconfig/font_types.hpp"
#include "atlas_region.hpp"
#include "libconfig/config.hpp"
#include "libinterop/render_geometry.hpp"
#include "libconfig/window_types.hpp"
#include "utility/abi_string.hpp"
#include "win32/string.hpp"

#include <dwrite.h>
#include <dwrite_1.h>
#include <dwrite_2.h>
#include <dwrite_3.h>
#include <winrt/base.h>

#include <algorithm>
#include <atomic>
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
class drawing_effect final : public IUnknown
{
  public:
    explicit drawing_effect(std::uint32_t color) noexcept : color_{color}
    {
    }

    ULONG STDMETHODCALLTYPE AddRef() noexcept override
    {
        return ++references_;
    }

    ULONG STDMETHODCALLTYPE Release() noexcept override
    {
        const auto remaining = --references_;
        if (remaining == 0)
        {
            delete this;
        }
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID interface_id, void **object) noexcept override
    {
        if (object == nullptr)
        {
            return E_POINTER;
        }
        if (interface_id == __uuidof(IUnknown))
        {
            *object = static_cast<IUnknown *>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    [[nodiscard]] std::uint32_t color() const noexcept
    {
        return color_;
    }

  private:
    std::atomic<ULONG> references_{1};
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

// family is a borrowed view. The caller must keep the backing string alive
// for the entire lifetime of text_engine.
struct font_fallback_entry
{
    win32::u16cstring_view family;
    DWRITE_UNICODE_RANGE range{0, 0x10FFFF};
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
namespace detail
{
inline std::array<font_fallback_entry, config::max_font_fallbacks> make_fallback_entries(
    const config::font_config &font) noexcept
{
    std::array<font_fallback_entry, config::max_font_fallbacks> result{};
    const auto count = std::min<std::size_t>(font.family_fallback_list.count, config::max_font_fallbacks);
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto &entry = font.family_fallback_list.entries[i];
        result[i] = font_fallback_entry{entry.family, DWRITE_UNICODE_RANGE{entry.range.first, entry.range.last}};
    }
    return result;
}

inline std::size_t fallback_count(const config::font_config &font) noexcept
{
    return std::clamp<std::size_t>(font.family_fallback_list.count, 1, config::max_font_fallbacks);
}
} // namespace detail

class text_engine
{
  public:
    explicit text_engine(const config::corehost_config &config)
        : text_engine(std::span<const font_fallback_entry>{detail::make_fallback_entries(config.font)}.first(
                          detail::fallback_count(config.font)),
                      config.font.size, config.font.ligatures, config.font.variation, config.font.variation_bold,
                      config.font.variation_italic, config.font.variation_bold_italic, config.font.anti_alias,
                      config.font.rendering_mode)
    {
    }

    explicit text_engine(
        std::span<const font_fallback_entry> families, float size, bool ligatures = false,
        const std::array<config::font_axis, 5> &variation = config::default_font_variation(),
        const std::array<config::font_axis, 5> &variation_bold = config::default_font_variation_bold(),
        const std::array<config::font_axis, 5> &variation_italic = config::default_font_variation_italic(),
        const std::array<config::font_axis, 5> &variation_bold_italic = config::default_font_variation_bold_italic(),
        config::font_anti_alias anti_alias = config::font_anti_alias::grayscale,
        config::font_rendering_mode rendering_mode = config::default_rendering_mode)
        : size_{size}, family_count_{std::min<std::size_t>(families.size(), config::max_font_fallbacks)},
          ligatures_{ligatures}, variation_{variation}, variation_bold_{variation_bold},
          variation_italic_{variation_italic}, variation_bold_italic_{variation_bold_italic}, anti_alias_{anti_alias},
          rendering_mode_{rendering_mode == config::font_rendering_mode::default_mode
                              ? DWRITE_RENDERING_MODE_NATURAL
                              : std::bit_cast<DWRITE_RENDERING_MODE>(rendering_mode)}
    {
        assert(family_count_ != 0);
        std::copy_n(families.begin(), family_count_, families_.begin());
        assert(size_ > 0.0f);
        winrt::com_ptr<IUnknown> unknown;
        winrt::check_hresult(
            ::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), unknown.put()));
        factory2_ = unknown.as<IDWriteFactory2>();
        factory6_ = unknown.as<IDWriteFactory6>();

        winrt::com_ptr<IDWriteRenderingParams> default_rendering_params;
        winrt::check_hresult(factory2_->CreateRenderingParams(default_rendering_params.put()));
        rendering_params_ = default_rendering_params.as<IDWriteRenderingParams1>();
        grayscale_enhanced_contrast_ = rendering_params_->GetGrayscaleEnhancedContrast();
        gamma_ratios_ = gamma_1_8_ratios();

        winrt::check_hresult(
            factory6_->GetSystemFontCollection(FALSE, DWRITE_FONT_FAMILY_MODEL_TYPOGRAPHIC, collection_.put()));
        winrt::com_ptr<IDWriteFontFallbackBuilder> builder;
        winrt::check_hresult(factory2_->CreateFontFallbackBuilder(builder.put()));

        if (ligatures_)
        {
            winrt::check_hresult(factory2_->CreateTypography(typography_.put()));
            const DWRITE_FONT_FEATURE feature{DWRITE_FONT_FEATURE_TAG_STANDARD_LIGATURES, 1};
            winrt::check_hresult(typography_->AddFontFeature(feature));
        }

        for (const auto &entry : families)
        {
            assert(!entry.family.empty());
            assert(entry.range.first <= entry.range.last);
            const WCHAR *name = reinterpret_cast<const wchar_t *>(entry.family.c_str());
            winrt::check_hresult(builder->AddMapping(&entry.range, 1, &name, 1, collection_.get()));
        }

        winrt::com_ptr<IDWriteFontFallback> system_fallback;
        winrt::check_hresult(factory2_->GetSystemFontFallback(system_fallback.put()));
        winrt::check_hresult(builder->AddMappings(system_fallback.get()));

        winrt::check_hresult(builder->CreateFontFallback(fallback_.put()));
        metrics_ =
            resolve_base_family(std::span<const font_fallback_entry>{families_.data(), family_count_}, fallback_.get());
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

    void set_size(interop::dip size)
    {
        assert(size > 0.0f);
        if (size == size_)
        {
            return;
        }
        size_ = size;
        metrics_ =
            resolve_base_family(std::span<const font_fallback_entry>{families_.data(), family_count_}, fallback_.get());
    }

    void rasterize(std::u16string_view text, std::vector<glyph_bitmap> &out, bool bold = false, bool italic = false,
                   std::span<const text_color_span> colors = {})
    {
        out.clear();
        regions_.clear();
        alpha_storage_.clear();

        assert(!text.empty());

        winrt::com_ptr<IDWriteTextLayout> layout;
        winrt::check_hresult(factory2_->CreateTextLayout(reinterpret_cast<const WCHAR *>(text.data()),
                                                         static_cast<UINT32>(text.size()), format_for(bold, italic),
                                                         100000.0f, 100000.0f, layout.put()));
        apply_typography(layout.get());
        if (italic)
        {
            winrt::check_hresult(layout->SetFontStyle(DWRITE_FONT_STYLE_OBLIQUE,
                                                      DWRITE_TEXT_RANGE{0, static_cast<UINT32>(text.size())}));
        }

        std::vector<winrt::com_ptr<drawing_effect>> effects;
        effects.reserve(colors.size());
        for (const auto &span : colors)
        {
            assert(span.length != 0);
            assert(span.offset + span.length <= text.size());
            winrt::com_ptr<drawing_effect> effect;
            effect.attach(new drawing_effect{span.color});
            winrt::check_hresult(layout->SetDrawingEffect(effect.get(), DWRITE_TEXT_RANGE{span.offset, span.length}));
            effects.push_back(std::move(effect));
        }

        auto renderer = winrt::make<run_renderer>(*this, false);
        winrt::check_hresult(layout->Draw(nullptr, renderer.get(), 0.0f, 0.0f));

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

    void rasterize_color(std::u16string_view text, std::vector<color_glyph_bitmap> &out)
    {
        out.clear();
        color_layers_.clear();
        color_alpha_storage_.clear();

        assert(!text.empty());

        winrt::com_ptr<IDWriteTextLayout> layout;
        winrt::check_hresult(factory2_->CreateTextLayout(reinterpret_cast<const WCHAR *>(text.data()),
                                                         static_cast<UINT32>(text.size()), text_format_.get(),
                                                         100000.0f, 100000.0f, layout.put()));
        apply_typography(layout.get());

        auto renderer = winrt::make<run_renderer>(*this, true);
        winrt::check_hresult(layout->Draw(nullptr, renderer.get(), 0.0f, 0.0f));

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

    void apply_typography(IDWriteTextLayout *layout) const
    {
        if (typography_ == nullptr || layout == nullptr)
        {
            return;
        }
        winrt::com_ptr<IDWriteTextLayout1> layout1;
        winrt::check_hresult(layout->QueryInterface(IID_PPV_ARGS(layout1.put())));
        winrt::check_hresult(layout1->SetTypography(typography_.get(), DWRITE_TEXT_RANGE{0, UINT32_MAX}));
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
                if (color_mode_)
                {
                    owner_.rasterize_color_run(*glyph_run, baseline_x, baseline_y);
                }
                else
                {
                    auto color = no_glyph_color;
                    if (drawing_effect_object != nullptr)
                    {
                        color = static_cast<drawing_effect *>(drawing_effect_object)->color();
                    }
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
        std::size_t offset{};
        std::size_t size{};
        std::uint32_t rgb{0xFFFFFF};
        std::int16_t width{};
        std::int16_t height{};
        std::int16_t left{};
        std::int16_t top{};
        std::uint8_t alpha_scale{255};
        glyph_color_kind kind{glyph_color_kind::monochrome};
    };

    static_assert(sizeof(color_layer) <= 32);

    struct glyph_region
    {
        interop::glyph_dimension width{};
        interop::glyph_dimension height{};
        std::int16_t left{};
        std::int16_t top{};
        std::uint32_t offset{};
        std::uint32_t size{};
        std::uint32_t color{no_glyph_color};
        bool standard_font{};
    };

    static_assert(sizeof(glyph_region) == 24);

    [[nodiscard]] winrt::com_ptr<IDWriteTextFormat3> make_format(const font_fallback_entry &family,
                                                                 const std::array<config::font_axis, 5> &axes,
                                                                 IDWriteFontFallback *fallback)
    {
        static_assert(sizeof(config::font_axis) == sizeof(DWRITE_FONT_AXIS_VALUE));
        const auto dwrite_axes = std::bit_cast<std::array<DWRITE_FONT_AXIS_VALUE, 5>>(axes);
        winrt::com_ptr<IDWriteTextFormat3> format;
        winrt::check_hresult(factory6_->CreateTextFormat(
            reinterpret_cast<const wchar_t *>(family.family.c_str()), collection_.get(), dwrite_axes.data(),
            static_cast<UINT32>(dwrite_axes.size()), size_, L"", format.put()));
        winrt::check_hresult(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
        auto format1 = format.as<IDWriteTextFormat1>();
        winrt::check_hresult(format1->SetFontFallback(fallback));
        return format;
    }

    [[nodiscard]] IDWriteTextFormat *format_for(bool bold, bool italic) const noexcept
    {
        if (bold && italic)
        {
            return bold_italic_format_.get();
        }
        if (bold)
        {
            return bold_format_.get();
        }
        if (italic)
        {
            return italic_format_.get();
        }
        return text_format_.get();
    }

    [[nodiscard]] cell_metrics resolve_base_family(std::span<const font_fallback_entry> families,
                                                   IDWriteFontFallback *fallback)
    {
        for (const auto &family : families)
        {
            UINT32 family_index = 0;
            BOOL exists = FALSE;
            winrt::check_hresult(collection_->FindFamilyName(reinterpret_cast<const wchar_t *>(family.family.c_str()),
                                                             &family_index, &exists));
            if (exists == FALSE)
            {
                continue;
            }

            text_format_ = make_format(family, variation_, fallback);
            bold_format_ = make_format(family, variation_bold_, fallback);
            italic_format_ = make_format(family, variation_italic_, fallback);
            bold_italic_format_ = make_format(family, variation_bold_italic_, fallback);

            winrt::com_ptr<IDWriteFontFamily> font_family;
            winrt::check_hresult(collection_->GetFontFamily(family_index, font_family.put()));
            winrt::com_ptr<IDWriteFont> font;
            winrt::check_hresult(font_family->GetFirstMatchingFont(
                DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, font.put()));
            winrt::com_ptr<IDWriteFontFace> base_face;
            winrt::check_hresult(font->CreateFontFace(base_face.put()));
            base_face_ = base_face;
            return measure_face(base_face.get(), size_);
        }

        assert(false);
        winrt::throw_hresult(DWRITE_E_NOFONT);
    }

    [[nodiscard]] static std::array<float, 4> gamma_1_8_ratios() noexcept
    {
        // Default DirectWrite grayscale gamma. The shader applies the same
        // polynomial as WT's DWrite_ApplyAlphaCorrection.
        return {0.148054421f, -0.894594550f, 1.47590804f, -0.324668258f};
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

    // Do not use IDWriteFontFace3::GetRecommendedRenderingMode here.
    // It selected modes that distorted (warped) glyphs for corehost's
    // Cascadia font sizes, so corehost intentionally keeps NATURAL rendering
    // and GRID_FIT_DEFAULT.
    //
    // Calls must use DWRITE_RENDERING_MODE_NATURAL + DWRITE_GRID_FIT_MODE_DEFAULT.

    void rasterize_color_run(const DWRITE_GLYPH_RUN &run, float origin_x, float origin_y)
    {
        winrt::com_ptr<IDWriteColorGlyphRunEnumerator> layers;
        const auto hr = factory2_->TranslateColorGlyphRun(origin_x, origin_y, &run, nullptr,
                                                          DWRITE_MEASURING_MODE_NATURAL, nullptr, 0, layers.put());
        if (hr == DWRITE_E_NOCOLOR)
        {
            rasterize_color_layer(run, origin_x, 0.0f, DWRITE_COLOR_F{1.0f, 1.0f, 1.0f, 1.0f},
                                  static_cast<UINT16>(0xFFFF));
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
            rasterize_color_layer(layer->glyphRun, layer->baselineOriginX, 0.0f, layer->runColor, layer->paletteIndex);
        }
    }

    void rasterize_color_layer(const DWRITE_GLYPH_RUN &run, float origin_x, float origin_y, DWRITE_COLOR_F color,
                               UINT16 palette_index)
    {
        winrt::com_ptr<IDWriteGlyphRunAnalysis> analysis;
        winrt::check_hresult(factory2_->CreateGlyphRunAnalysis(
            &run, nullptr, rendering_mode_, DWRITE_MEASURING_MODE_NATURAL, DWRITE_GRID_FIT_MODE_DEFAULT,
            anti_alias_ == config::font_anti_alias::cleartype ? DWRITE_TEXT_ANTIALIAS_MODE_CLEARTYPE
                                                              : DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE,
            origin_x, origin_y, analysis.put()));

        RECT bounds{};
        winrt::check_hresult(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &bounds));
        if (bounds.right <= bounds.left || bounds.bottom <= bounds.top)
        {
            return;
        }

        const auto width = static_cast<std::size_t>(bounds.right - bounds.left);
        const auto height = static_cast<std::size_t>(bounds.bottom - bounds.top);
        const auto offset = color_alpha_storage_.size();
        color_alpha_storage_.resize(offset + width * height);
        winrt::check_hresult(analysis->CreateAlphaTexture(DWRITE_TEXTURE_ALIASED_1x1, &bounds,
                                                          color_alpha_storage_.data() + offset,
                                                          static_cast<UINT32>(width * height)));

        const auto kind = palette_index != 0xFFFF ? glyph_color_kind::color : glyph_color_kind::monochrome;
        const auto alpha_scale = kind == glyph_color_kind::color ? color_byte(color.a) : std::uint8_t{255};

        color_layers_.push_back(color_layer{
            .offset = offset,
            .size = width * height,
            .rgb = kind == glyph_color_kind::color ? (static_cast<std::uint32_t>(color_byte(color.r)) << 16 |
                                                      static_cast<std::uint32_t>(color_byte(color.g)) << 8 |
                                                      static_cast<std::uint32_t>(color_byte(color.b)))
                                                   : 0xFFFFFFu,
            .width = static_cast<std::int16_t>(width),
            .height = static_cast<std::int16_t>(height),
            .left = static_cast<std::int16_t>(bounds.left),
            .top = static_cast<std::int16_t>(bounds.top),
            .alpha_scale = alpha_scale,
            .kind = kind,
        });
    }

    void rasterize_run(const DWRITE_GLYPH_RUN &run, float origin_x = 0.0f, float origin_y = 0.0f,
                       std::uint32_t color = no_glyph_color)
    {
        winrt::com_ptr<IDWriteGlyphRunAnalysis> analysis;
        winrt::check_hresult(factory2_->CreateGlyphRunAnalysis(
            &run, nullptr, rendering_mode_, DWRITE_MEASURING_MODE_NATURAL, DWRITE_GRID_FIT_MODE_DEFAULT,
            anti_alias_ == config::font_anti_alias::cleartype ? DWRITE_TEXT_ANTIALIAS_MODE_CLEARTYPE
                                                              : DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE,
            origin_x, origin_y, analysis.put()));

        RECT bounds{};
        winrt::check_hresult(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &bounds));
        if (bounds.right <= bounds.left || bounds.bottom <= bounds.top)
        {
            return;
        }

        const auto width = static_cast<std::size_t>(bounds.right - bounds.left);
        const auto height = static_cast<std::size_t>(bounds.bottom - bounds.top);
        assert(width <= static_cast<std::size_t>(std::numeric_limits<std::int16_t>::max()));
        assert(height <= static_cast<std::size_t>(std::numeric_limits<std::int16_t>::max()));
        assert(bounds.left >= std::numeric_limits<std::int16_t>::min() &&
               bounds.left <= std::numeric_limits<std::int16_t>::max());
        assert(bounds.top >= std::numeric_limits<std::int16_t>::min() &&
               bounds.top <= std::numeric_limits<std::int16_t>::max());
        assert(width * height <= std::numeric_limits<std::uint32_t>::max());
        const auto offset = alpha_storage_.size();
        assert(offset <= std::numeric_limits<std::uint32_t>::max());
        assert(offset + width * height <= std::numeric_limits<std::uint32_t>::max());
        alpha_storage_.resize(offset + width * height);
        winrt::check_hresult(analysis->CreateAlphaTexture(
            DWRITE_TEXTURE_ALIASED_1x1, &bounds, alpha_storage_.data() + offset, static_cast<UINT32>(width * height)));

        regions_.push_back(glyph_region{
            .width = static_cast<std::int16_t>(width),
            .height = static_cast<std::int16_t>(height),
            .left = static_cast<std::int16_t>(bounds.left),
            .top = static_cast<std::int16_t>(bounds.top),
            .offset = static_cast<std::uint32_t>(offset),
            .size = static_cast<std::uint32_t>(width * height),
            .color = color,
            .standard_font = run.fontFace == base_face_.get(),
        });
    }

    winrt::com_ptr<IDWriteFactory2> factory2_;
    winrt::com_ptr<IDWriteFactory6> factory6_;
    winrt::com_ptr<IDWriteFontCollection2> collection_;
    std::array<font_fallback_entry, config::max_font_fallbacks> families_{};
    std::size_t family_count_{};
    winrt::com_ptr<IDWriteFontFallback> fallback_;
    winrt::com_ptr<IDWriteTypography> typography_;
    winrt::com_ptr<IDWriteFontFace> base_face_;
    std::array<config::font_axis, 5> variation_{};
    std::array<config::font_axis, 5> variation_bold_{};
    std::array<config::font_axis, 5> variation_italic_{};
    std::array<config::font_axis, 5> variation_bold_italic_{};
    config::font_anti_alias anti_alias_{config::font_anti_alias::grayscale};
    DWRITE_RENDERING_MODE rendering_mode_{DWRITE_RENDERING_MODE_DEFAULT};
    winrt::com_ptr<IDWriteTextFormat3> text_format_;
    winrt::com_ptr<IDWriteTextFormat3> bold_format_;
    winrt::com_ptr<IDWriteTextFormat3> italic_format_;
    winrt::com_ptr<IDWriteTextFormat3> bold_italic_format_;
    winrt::com_ptr<IDWriteRenderingParams1> rendering_params_;
    interop::render grayscale_enhanced_contrast_{};
    std::array<interop::render, 4> gamma_ratios_{};
    interop::dip size_{};
    bool ligatures_{};
    cell_metrics metrics_{};

    std::vector<glyph_region> regions_;
    std::vector<std::uint8_t> alpha_storage_;
    std::vector<color_layer> color_layers_;
    std::vector<std::uint8_t> color_alpha_storage_;
};

} // namespace corehost::uitext

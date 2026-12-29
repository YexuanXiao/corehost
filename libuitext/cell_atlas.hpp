#pragma once

#include "box_drawing_glyphs.hpp"
#include "glyph_atlas.hpp"
#include "permanent_cache.hpp"
#include "safe_glyph_cache.hpp"
#include "text_engine.hpp"
#include "transient_cache.hpp"
#include "two_generation_cache.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace corehost::uitext
{
// Alpha-only atlas facade.
// Cache policy lives in the cache classes; this class only rasterizes glyphs,
// decides which cache is appropriate, and owns the shared atlas storage.
class cell_atlas
{
  public:
    explicit cell_atlas(text_engine &engine, std::uint32_t size = 1024) : engine_{engine}, atlas_{size}
    {
    }

    void reset()
    {
        invalidate_caches();
        transient_cache_.clear();
        atlas_.reset();
        ++generation_;
    }

    [[nodiscard]] std::uint64_t generation() const noexcept
    {
        return generation_;
    }

    [[nodiscard]] std::uint64_t scalar_cache_generation() const noexcept
    {
        return shared_cache_.generation();
    }

    void set_shared_capacity(std::size_t cells) noexcept
    {
        if (shared_cache_.set_capacity(cells))
        {
            ascii_cache_.clear();
            atlas_.request_reset();
        }
    }

    [[nodiscard]] bool needs_reset() const noexcept
    {
        return atlas_.needs_reset();
    }

    void begin_frame() noexcept
    {
        if (atlas_.begin_frame())
        {
            invalidate_caches();
            ++generation_;
        }
        transient_cache_.begin_frame();
    }

    [[nodiscard]] const atlas_region *find_or_add(char16_t scalar, font_style style = font_style::regular)
    {
        assert(scalar < 0xD800 || scalar > 0xDFFF);

        const bool ascii = scalar <= 0x7F;
        const auto key = glyph_cache_key(scalar, style);
        if (ascii)
        {
            if (const auto *found = ascii_cache_.find(key))
            {
                return found;
            }
        }
        else
        {
            if (box_drawing::contains(scalar))
            {
                return find_or_add_box_mask(scalar);
            }
            if (!is_safe_non_ascii_glyph_cache_key(scalar))
            {
                return nullptr;
            }
            if (const auto *region = shared_cache_.find(key))
            {
                return region;
            }
        }

        const std::array<char16_t, 1> text{scalar};
        engine_.rasterize(std::u16string_view{text.data(), text.size()}, scratch_, style);
        if (scratch_.empty() || scratch_.front().alpha.empty())
        {
            return nullptr;
        }

        const auto &glyph = scratch_.front();
        assert(glyph.width > 0 && glyph.height > 0);
        const auto width = static_cast<std::uint32_t>(glyph.width);
        const auto height = static_cast<std::uint32_t>(glyph.height);
        if (!glyph.standard_font)
        {
            return fallback_cache_.find_or_add(key, atlas_, width, height, glyph.left, glyph.top, glyph.alpha);
        }
        if (!ascii && shared_cache_.capacity() == 0)
        {
            return add_transient_glyph(glyph);
        }
        const auto *region =
            ascii ? ascii_cache_.find_or_add(key, atlas_, width, height, glyph.left, glyph.top, glyph.alpha)
                  : shared_cache_.find_or_add(key, atlas_, width, height, glyph.left, glyph.top, glyph.alpha);
        return region != nullptr ? region : add_transient_glyph(glyph);
    }

    [[nodiscard]] const atlas_region *find_or_add_mask(std::uint32_t key, std::uint32_t width, std::uint32_t height,
                                                       std::span<const std::uint8_t> alpha, int left = 0, int top = 0)
    {
        return mask_cache_.find_or_add(key, atlas_, width, height, left, top, alpha);
    }

    [[nodiscard]] const atlas_region *find_or_add_transient(char16_t primary, font_style style = font_style::regular)
    {
        if (box_drawing::contains(primary))
        {
            if (const auto *region = find_or_add_box_mask(primary))
            {
                return region;
            }
        }

        if (style != font_style::regular && is_safe_glyph_cache_key(primary))
        {
            return find_or_add(primary, style);
        }

        const char16_t text[1]{primary};
        return find_or_add_transient(std::u16string_view{text, 1}, style);
    }

    [[nodiscard]] const atlas_region *find_or_add_transient(std::u16string_view text,
                                                            font_style style = font_style::regular)
    {
        if (text.empty())
        {
            return nullptr;
        }

        engine_.rasterize(text, scratch_, style);
        if (scratch_.empty() || scratch_.front().alpha.empty())
        {
            return nullptr;
        }
        return add_transient_glyph(scratch_.front());
    }

    // Shaped text is rendered as transient atlas entries. The input is the
    // complete text run, so DirectWrite can join and reorder glyphs correctly.
    // These entries are intentionally not cached.
    [[nodiscard]] bool find_or_add_transient_runs(std::u16string_view text, font_style style,
                                                  std::vector<atlas_region> &out,
                                                  std::span<const text_color_span> colors = {},
                                                  std::span<const text_cell_span> cells = {})
    {
        out.clear();
        if (text.empty())
        {
            return false;
        }

        engine_.rasterize(text, scratch_, style, colors, cells);
        for (const auto &glyph : scratch_)
        {
            if (glyph.width <= 0 || glyph.height <= 0 || glyph.alpha.empty())
            {
                continue;
            }
            const auto *region =
                transient_cache_.add(atlas_, static_cast<std::uint32_t>(glyph.width),
                                     static_cast<std::uint32_t>(glyph.height), glyph.left, glyph.top, glyph.alpha);
            if (region == nullptr)
            {
                return false;
            }
            atlas_region value = *region;
            value.color = glyph.color;
            out.push_back(value);
        }
        return !out.empty();
    }

    // Row-lifetime shaped glyphs. The regions live in the permanent atlas
    // shelves and stay valid until the atlas is reset or the owning row is
    // repainted with different text.
    [[nodiscard]] bool find_or_add_row_runs(std::u16string_view text, font_style style, std::vector<atlas_region> &out,
                                            std::span<const text_color_span> colors = {},
                                            std::span<const text_cell_span> cells = {}, bool *contains_color = nullptr)
    {
        out.clear();
        if (contains_color != nullptr)
        {
            *contains_color = false;
        }
        if (text.empty())
        {
            return false;
        }

        const auto color_glyphs = engine_.rasterize(text, scratch_, style, colors, cells, contains_color != nullptr);
        if (contains_color != nullptr)
        {
            *contains_color = color_glyphs;
        }
        if (color_glyphs)
        {
            out.clear();
            return true;
        }
        for (const auto &glyph : scratch_)
        {
            if (glyph.width <= 0 || glyph.height <= 0 || glyph.alpha.empty())
            {
                continue;
            }
            atlas_region region{};
            if (!atlas_.add(static_cast<std::uint32_t>(glyph.width), static_cast<std::uint32_t>(glyph.height),
                            glyph.left, glyph.top, false, glyph.alpha, region))
            {
                for (const auto &allocated : out)
                {
                    atlas_.release(allocated);
                }
                out.clear();
                return false;
            }
            region.color = glyph.color;
            out.push_back(region);
        }
        return !out.empty();
    }

    void release_row_runs(std::span<const atlas_region> regions) noexcept
    {
        for (const auto &region : regions)
        {
            atlas_.release(region);
        }
    }

    [[nodiscard]] std::span<const std::uint8_t> pixels() const noexcept
    {
        return atlas_.pixels();
    }

    [[nodiscard]] std::uint32_t size() const noexcept
    {
        return atlas_.size();
    }

    [[nodiscard]] bool dirty() const noexcept
    {
        return atlas_.dirty();
    }

    void clear_dirty() noexcept
    {
        atlas_.clear_dirty();
    }

    void mark_dirty() noexcept
    {
        atlas_.mark_dirty();
    }

  private:
    void invalidate_caches() noexcept
    {
        ascii_cache_.clear();
        shared_cache_.invalidate();
        mask_cache_.clear();
        fallback_cache_.clear();
    }

    static constexpr std::uint32_t box_mask_max_width = 128;
    static constexpr std::uint32_t box_mask_max_height = 128;

    [[nodiscard]] static std::uint32_t glyph_cache_key(char16_t scalar, font_style style) noexcept
    {
        return static_cast<std::uint32_t>(scalar) | (static_cast<std::uint32_t>(style) << 16);
    }

    [[nodiscard]] const atlas_region *add_transient_glyph(const glyph_bitmap &glyph)
    {
        assert(glyph.width > 0 && glyph.height > 0);
        assert(!glyph.alpha.empty());
        return transient_cache_.add(atlas_, static_cast<std::uint32_t>(glyph.width),
                                    static_cast<std::uint32_t>(glyph.height), glyph.left, glyph.top, glyph.alpha);
    }

    [[nodiscard]] const atlas_region *find_or_add_box_mask(char16_t scalar)
    {
        const auto &metrics = engine_.metrics();
        const auto width = std::max(1u, static_cast<std::uint32_t>(std::lround(metrics.advance)));
        const auto height = std::max(
            1u, static_cast<std::uint32_t>(std::ceil(metrics.ascent + metrics.descent + metrics.line_gap)) + 1u);
        if (width > box_mask_max_width || height > box_mask_max_height)
        {
            return nullptr;
        }

        const auto size = static_cast<std::size_t>(width) * height;
        const auto mask = std::span<std::uint8_t>{box_mask_scratch_}.first(size);
        if (!box_drawing::rasterize(scalar, width, height, mask))
        {
            return nullptr;
        }
        return find_or_add_mask(scalar, width, height, mask, 0, -static_cast<int>(std::lround(metrics.ascent)));
    }

    text_engine &engine_;
    glyph_atlas atlas_;
    permanent_cache<std::uint32_t> ascii_cache_;
    two_generation_cache<std::uint32_t> shared_cache_;
    permanent_cache<std::uint32_t> fallback_cache_;
    permanent_cache<std::uint32_t> mask_cache_;
    transient_cache transient_cache_;
    std::uint64_t generation_{};
    std::vector<glyph_bitmap> scratch_;
    std::array<std::uint8_t, box_mask_max_width * box_mask_max_height> box_mask_scratch_{};
};
} // namespace corehost::uitext

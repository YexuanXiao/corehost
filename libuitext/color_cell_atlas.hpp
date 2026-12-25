#pragma once

#include "text_engine.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace corehost::uitext
{

struct color_atlas_region
{
    interop::atlas_dimension x{};
    interop::atlas_dimension y{};
    interop::atlas_dimension width{};
    interop::atlas_dimension height : 15 {};
    std::uint16_t kind : 1 {};
    std::int32_t left{};
    std::int32_t top{};
};

static_assert(sizeof(color_atlas_region) == 16);

struct color_cache_key
{
    std::u16string text;
    std::vector<text_color_span> colors;
    std::uint32_t foreground{no_glyph_color};

    friend bool operator==(const color_cache_key &, const color_cache_key &) = default;
};

struct color_cache_key_view
{
    std::u16string_view text;
    std::span<const text_color_span> colors;
    std::uint32_t foreground{no_glyph_color};
};

[[nodiscard]] inline std::size_t mix_color_hash(std::size_t seed, std::size_t part) noexcept
{
    return seed ^ (part + 0x9e3779b9u + (seed << 6) + (seed >> 2));
}

struct color_cache_key_hash
{
    using is_transparent = void;

    [[nodiscard]] std::size_t operator()(const color_cache_key &value) const noexcept
    {
        return hash_parts(value.text, value.colors, value.foreground);
    }

    [[nodiscard]] std::size_t operator()(const color_cache_key_view &value) const noexcept
    {
        return hash_parts(value.text, value.colors, value.foreground);
    }

  private:
    [[nodiscard]] static std::size_t hash_parts(std::u16string_view text, std::span<const text_color_span> colors,
                                                std::uint32_t foreground) noexcept
    {
        auto result = std::hash<std::u16string_view>{}(text);
        for (const auto &span : colors)
        {
            result = mix_color_hash(result, std::hash<std::uint32_t>{}(span.offset));
            result = mix_color_hash(result, std::hash<std::uint32_t>{}(span.length));
            result = mix_color_hash(result, std::hash<std::uint32_t>{}(span.color));
        }
        result = mix_color_hash(result, std::hash<std::uint32_t>{}(foreground));
        return result;
    }
};

struct color_cache_key_equal
{
    using is_transparent = void;

    [[nodiscard]] bool operator()(const color_cache_key &left, const color_cache_key &right) const noexcept
    {
        return left == right;
    }

    [[nodiscard]] bool operator()(const color_cache_key &left, const color_cache_key_view &right) const noexcept
    {
        return left.text == right.text && left.foreground == right.foreground &&
               std::equal(left.colors.begin(), left.colors.end(), right.colors.begin(), right.colors.end());
    }

    [[nodiscard]] bool operator()(const color_cache_key_view &left, const color_cache_key &right) const noexcept
    {
        return (*this)(right, left);
    }
};

struct u16string_hash
{
    using is_transparent = void;

    [[nodiscard]] std::size_t operator()(std::u16string_view value) const noexcept
    {
        return std::hash<std::u16string_view>{}(value);
    }
};

struct u16string_equal
{
    using is_transparent = void;

    [[nodiscard]] bool operator()(std::u16string_view left, std::u16string_view right) const noexcept
    {
        return left == right;
    }
};

// RGBA atlas for color glyph layers. This atlas is intentionally separate from
// cell_atlas: it never stores monochrome cell glyphs and does not cache
// clusters. Region storage and shelf allocation are reset every frame.
class color_cell_atlas
{
  public:
    color_cell_atlas(text_engine &engine, std::uint32_t size = 1024)
        : engine_{engine}, size_{size}, pixels_(static_cast<std::size_t>(size) * size * 4, 0)
    {
        assert(size_ > 0);
        pixels_[0] = 0xFF;
        pixels_[1] = 0xFF;
        pixels_[2] = 0xFF;
        pixels_[3] = 0xFF;
        dirty_ = true;
    }

    void begin_frame() noexcept
    {
        if (growth_requested_)
        {
            if (size_ < 4096)
            {
                size_ *= 2;
                reset_storage(true);
            }
            else
            {
                growth_requested_ = false;
            }
        }
    }

    [[nodiscard]] std::uint64_t generation() const noexcept
    {
        return generation_;
    }

    void reset() noexcept
    {
        reset_storage(false);
    }

    [[nodiscard]] std::span<const color_atlas_region> find_or_add(std::u16string_view text,
                                                                  std::span<const text_color_span> colors,
                                                                  std::uint32_t foreground)
    {
        if (text.empty())
        {
            return {};
        }

        // Rasterizing every text run through the color path is expensive for
        // ordinary CJK/Indic/Arabic runs. Remember which complete strings have
        // no color layers so repeated row paints can skip that work.
        const color_cache_key_view key_view{text, colors, foreground};
        if (monochrome_.find(text) != monochrome_.end())
        {
            return {};
        }

        const auto cached_regions = region_cache_.find(key_view);
        if (cached_regions != region_cache_.end())
        {
            return cached_regions->second;
        }

        color_cache_key key{std::u16string{text}, std::vector<text_color_span>{colors.begin(), colors.end()},
                            foreground};
        const auto cached = color_cache_.find(key_view);
        if (cached != color_cache_.end())
        {
            scratch_.clear();
            scratch_.reserve(cached->second.size());
            for (const auto &layer : cached->second)
            {
                scratch_.push_back(color_glyph_bitmap{.alpha = layer.alpha,
                                                      .rgb = layer.rgb,
                                                      .width = layer.width,
                                                      .height = layer.height,
                                                      .left = layer.left,
                                                      .top = layer.top,
                                                      .alpha_scale = layer.alpha_scale,
                                                      .kind = layer.kind});
            }
        }
        else
        {
            engine_.rasterize_color(text, scratch_, colors, foreground);
            bool has_color = false;
            for (const auto &layer : scratch_)
            {
                has_color = has_color || layer.kind == glyph_color_kind::color;
            }
            if (!has_color)
            {
                if (monochrome_.size() < monochrome_cache_limit)
                {
                    monochrome_.emplace(key.text);
                }
                return {};
            }
            cache_color_layers(key);
        }
        auto &regions = regions_;
        const auto first_region = regions.size();
        const auto saved_shelf_x = shelf_x_;
        const auto saved_shelf_y = shelf_y_;
        const auto saved_shelf_height = shelf_height_;
        for (const auto &layer : scratch_)
        {
            const auto width = static_cast<std::uint32_t>(layer.width);
            const auto height = static_cast<std::uint32_t>(layer.height);
            assert(width != 0 && height != 0);
            assert(layer.alpha.size() == static_cast<std::size_t>(width) * height);
            if (width + 2 > size_ || height + 2 > size_)
            {
                // A dropped layer would be a corrupt glyph; do not cache a
                // partial multi-layer run.
                growth_requested_ = size_ < 4096;
                return rollback_color_layers(first_region, saved_shelf_x, saved_shelf_y, saved_shelf_height);
            }

            if (shelf_x_ + width + 2 > size_)
            {
                shelf_x_ = 0;
                shelf_y_ += shelf_height_ + 2;
                shelf_height_ = 0;
            }
            if (shelf_y_ + height + 2 > size_)
            {
                growth_requested_ = size_ < 4096;
                return rollback_color_layers(first_region, saved_shelf_x, saved_shelf_y, saved_shelf_height);
            }

            assert(shelf_x_ + 1 <= std::numeric_limits<std::uint16_t>::max());
            assert(shelf_y_ + 1 <= std::numeric_limits<std::uint16_t>::max());
            assert(width <= std::numeric_limits<std::uint16_t>::max());
            assert(height <= 0x7FFFu);
            color_atlas_region region{};
            region.x = static_cast<std::uint16_t>(shelf_x_ + 1);
            region.y = static_cast<std::uint16_t>(shelf_y_ + 1);
            region.width = static_cast<std::uint16_t>(width);
            region.height = static_cast<std::uint16_t>(height);
            region.left = layer.left;
            region.top = layer.top;
            region.kind = layer.kind == glyph_color_kind::color ? 1 : 0;
            const auto red = static_cast<std::uint8_t>((layer.rgb >> 16) & 0xFF);
            const auto green = static_cast<std::uint8_t>((layer.rgb >> 8) & 0xFF);
            const auto blue = static_cast<std::uint8_t>(layer.rgb & 0xFF);
            for (std::uint32_t row = 0; row < height; ++row)
            {
                const auto alpha_row = layer.alpha.subspan(static_cast<std::size_t>(row) * width, width);
                auto *destination = pixels_.data() + (static_cast<std::size_t>(region.y + row) * size_ + region.x) * 4;
                for (std::uint32_t column = 0; column < width; ++column)
                {
                    const auto alpha = static_cast<std::uint8_t>(
                        (static_cast<std::uint32_t>(alpha_row[column]) * layer.alpha_scale + 127) / 255);
                    destination[column * 4 + 0] = red;
                    destination[column * 4 + 1] = green;
                    destination[column * 4 + 2] = blue;
                    destination[column * 4 + 3] = alpha;
                }
            }

            regions.push_back(region);
            shelf_x_ += width + 2;
            shelf_height_ = std::max(shelf_height_, height);
            dirty_ = true;
        }

        std::vector<color_atlas_region> cached_region_list{regions.begin() + static_cast<std::ptrdiff_t>(first_region),
                                                           regions.end()};
        const auto inserted = region_cache_.emplace(std::move(key), std::move(cached_region_list));
        return inserted.first->second;
    }

    [[nodiscard]] std::span<const std::uint8_t> pixels() const noexcept
    {
        return pixels_;
    }

    [[nodiscard]] color_atlas_region add_image(std::span<const std::uint8_t> rgba, std::uint32_t width,
                                               std::uint32_t height) noexcept
    {
        if (width == 0 || height == 0 || width + 2 > size_ || height + 2 > size_ ||
            rgba.size() < static_cast<std::size_t>(width) * height * 4)
        {
            return {};
        }

        if (shelf_x_ + width + 2 > size_)
        {
            shelf_x_ = 0;
            shelf_y_ += shelf_height_ + 2;
            shelf_height_ = 0;
        }
        if (shelf_y_ + height + 2 > size_)
        {
            return {};
        }

        assert(shelf_x_ + 1 <= std::numeric_limits<std::uint16_t>::max());
        assert(shelf_y_ + 1 <= std::numeric_limits<std::uint16_t>::max());
        assert(width <= std::numeric_limits<std::uint16_t>::max());
        assert(height <= 0x7FFFu);
        color_atlas_region region{};
        region.x = static_cast<std::uint16_t>(shelf_x_ + 1);
        region.y = static_cast<std::uint16_t>(shelf_y_ + 1);
        region.width = static_cast<std::uint16_t>(width);
        region.height = static_cast<std::uint16_t>(height);
        for (std::uint32_t row = 0; row < height; ++row)
        {
            const auto *source = rgba.data() + static_cast<std::size_t>(row) * width * 4;
            auto *destination = pixels_.data() + (static_cast<std::size_t>(region.y + row) * size_ + region.x) * 4;
            std::copy_n(source, static_cast<std::size_t>(width) * 4, destination);
        }

        regions_.push_back(region);
        shelf_x_ += width + 2;
        shelf_height_ = std::max(shelf_height_, height);
        dirty_ = true;
        return region;
    }
    [[nodiscard]] std::uint32_t size() const noexcept
    {
        return size_;
    }

    [[nodiscard]] bool dirty() const noexcept
    {
        return dirty_;
    }

    void clear_dirty() noexcept
    {
        dirty_ = false;
    }

    void mark_dirty() noexcept
    {
        dirty_ = true;
    }

  private:
    void reset_storage(bool resize_pixels) noexcept
    {
        if (resize_pixels)
        {
            pixels_.assign(static_cast<std::size_t>(size_) * size_ * 4, 0);
        }
        else
        {
            std::fill(pixels_.begin(), pixels_.end(), std::uint8_t{0});
        }
        pixels_[0] = 0xFF;
        pixels_[1] = 0xFF;
        pixels_[2] = 0xFF;
        pixels_[3] = 0xFF;
        regions_.clear();
        region_cache_.clear();
        monochrome_.clear();
        color_cache_.clear();
        shelf_x_ = 0;
        shelf_y_ = 1;
        shelf_height_ = 0;
        growth_requested_ = false;
        ++generation_;
        dirty_ = true;
    }

    [[nodiscard]] std::span<const color_atlas_region> rollback_color_layers(std::size_t first_region,
                                                                            std::uint32_t shelf_x,
                                                                            std::uint32_t shelf_y,
                                                                            std::uint32_t shelf_height) noexcept
    {
        regions_.resize(first_region);
        shelf_x_ = shelf_x;
        shelf_y_ = shelf_y;
        shelf_height_ = shelf_height;
        return {};
    }

    struct cached_color_layer
    {
        std::vector<std::uint8_t> alpha;
        std::uint32_t rgb{0xFFFFFF};
        std::int16_t width{};
        std::int16_t height{};
        std::int16_t left{};
        std::int16_t top{};
        std::uint8_t alpha_scale{255};
        glyph_color_kind kind{glyph_color_kind::monochrome};
    };

    static constexpr std::size_t monochrome_cache_limit = 4096;
    static constexpr std::size_t color_cache_limit = 1024;

    void cache_color_layers(const color_cache_key &key)
    {
        if (color_cache_.size() >= color_cache_limit)
        {
            return;
        }
        std::vector<cached_color_layer> layers;
        layers.reserve(scratch_.size());
        for (const auto &layer : scratch_)
        {
            cached_color_layer cached;
            cached.alpha.assign(layer.alpha.begin(), layer.alpha.end());
            cached.rgb = layer.rgb;
            cached.width = layer.width;
            cached.height = layer.height;
            cached.left = layer.left;
            cached.top = layer.top;
            cached.alpha_scale = layer.alpha_scale;
            cached.kind = layer.kind;
            layers.push_back(std::move(cached));
        }
        color_cache_.emplace(key, std::move(layers));
    }

    text_engine &engine_;
    std::uint32_t size_{};
    std::vector<std::uint8_t> pixels_;
    std::vector<color_atlas_region> regions_;
    std::vector<color_glyph_bitmap> scratch_;
    std::unordered_set<std::u16string, u16string_hash, u16string_equal> monochrome_;
    std::unordered_map<color_cache_key, std::vector<cached_color_layer>, color_cache_key_hash, color_cache_key_equal>
        color_cache_;
    std::unordered_map<color_cache_key, std::vector<color_atlas_region>, color_cache_key_hash, color_cache_key_equal>
        region_cache_;
    std::uint32_t shelf_x_{};
    std::uint32_t shelf_y_{1};
    std::uint32_t shelf_height_{};
    std::uint64_t generation_{};
    bool growth_requested_{};
    bool dirty_{};
};

} // namespace corehost::uitext

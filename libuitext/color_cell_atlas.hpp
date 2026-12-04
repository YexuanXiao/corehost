#pragma once

#include "text_engine.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

namespace corehost::uitext
{

struct color_atlas_region
{
    std::uint16_t x{};
    std::uint16_t y{};
    std::uint16_t width{};
    std::uint16_t height : 15 {};
    std::uint16_t kind : 1 {};
    std::int32_t left{};
    std::int32_t top{};
};

static_assert(sizeof(color_atlas_region) == 16);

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
        regions_.clear();
        shelf_x_ = 0;
        shelf_y_ = 1;
        shelf_height_ = 0;
        dirty_ = false;
    }

    [[nodiscard]] std::span<const color_atlas_region> find_or_add(std::u16string_view text)
    {
        if (text.empty())
        {
            return {};
        }

        engine_.rasterize_color(text, scratch_);
        bool has_color = false;
        for (const auto &layer : scratch_)
        {
            has_color = has_color || layer.kind == glyph_color_kind::color;
        }
        if (!has_color)
        {
            return {};
        }
        auto &regions = regions_;
        const auto first_region = regions.size();
        for (const auto &layer : scratch_)
        {
            const auto width = static_cast<std::uint32_t>(layer.width);
            const auto height = static_cast<std::uint32_t>(layer.height);
            if (width + 2 > size_ || height + 2 > size_)
            {
                continue;
            }

            if (shelf_x_ + width + 2 > size_)
            {
                shelf_x_ = 0;
                shelf_y_ += shelf_height_ + 2;
                shelf_height_ = 0;
            }
            if (shelf_y_ + height + 2 > size_)
            {
                break;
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

        return std::span<const color_atlas_region>{regions.data() + first_region, regions.size() - first_region};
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
    text_engine &engine_;
    std::uint32_t size_{};
    std::vector<std::uint8_t> pixels_;
    std::vector<color_atlas_region> regions_;
    std::vector<color_glyph_bitmap> scratch_;
    std::uint32_t shelf_x_{};
    std::uint32_t shelf_y_{1};
    std::uint32_t shelf_height_{};
    bool dirty_{};
};

} // namespace corehost::uitext

#pragma once

#include "atlas_region.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace corehost::uitext
{
// Owns the alpha atlas pixels, shelf allocation, growth and dirty state.
// Cache classes decide which regions to keep; this class only stores them.
class glyph_atlas
{
  public:
    explicit glyph_atlas(std::uint32_t size = 1024)
        : size_{size}, pixels_(static_cast<std::size_t>(size) * size, 0),
          transient_rows_{std::max<std::uint32_t>(2, size / 4)}
    {
        assert(size_ > 0);
        pixels_.front() = 0xFF;
        shelf_y_ = transient_rows_;
        dirty_ = true;
    }

    void reset()
    {
        pixels_.assign(static_cast<std::size_t>(size_) * size_, 0);
        pixels_.front() = 0xFF;
        shelf_x_ = 0;
        shelf_y_ = transient_rows_;
        shelf_height_ = 0;
        transient_x_ = 0;
        transient_y_ = 1;
        transient_height_ = 0;
        free_regions_.clear();
        reset_requested_ = false;
        growth_requested_ = false;
        dirty_ = true;
    }

    // Returns true when the whole atlas was reset or enlarged. Cache maps must
    // be cleared by the owner in that case.
    bool begin_frame() noexcept
    {
        bool reset = false;
        if (growth_requested_ && size_ < 8192)
        {
            size_ *= 2;
            transient_rows_ = std::max<std::uint32_t>(2, size_ / 4);
            pixels_.assign(static_cast<std::size_t>(size_) * size_, 0);
            pixels_.front() = 0xFF;
            shelf_x_ = 0;
            shelf_y_ = transient_rows_;
            shelf_height_ = 0;
            free_regions_.clear();
            growth_requested_ = false;
            reset = true;
        }
        else if (growth_requested_)
        {
            growth_requested_ = false;
        }

        if (reset_requested_)
        {
            reset = true;
        }

        if (reset)
        {
            pixels_.assign(static_cast<std::size_t>(size_) * size_, 0);
            pixels_.front() = 0xFF;
            shelf_x_ = 0;
            shelf_y_ = transient_rows_;
            shelf_height_ = 0;
            free_regions_.clear();
            reset_requested_ = false;
            dirty_ = true;
        }

        transient_x_ = 0;
        transient_y_ = 1;
        transient_height_ = 0;
        return reset;
    }

    [[nodiscard]] bool needs_reset() const noexcept
    {
        return reset_requested_ || growth_requested_;
    }

    void request_reset() noexcept
    {
        reset_requested_ = true;
    }

    void release(atlas_region region) noexcept
    {
        assert(!region.transient);
        assert(std::none_of(free_regions_.begin(), free_regions_.end(), same_region_predicate{region}));
        region.color = no_glyph_color;
        free_regions_.push_back(region);
    }

    [[nodiscard]] std::size_t free_region_count() const noexcept
    {
        return free_regions_.size();
    }

    [[nodiscard]] bool add(std::uint32_t width, std::uint32_t height, int left, int top, bool transient,
                           std::span<const std::uint8_t> alpha, atlas_region &out) noexcept
    {
        assert(width != 0);
        assert(height != 0);
        assert(alpha.size() == static_cast<std::size_t>(width) * height);

        if (width + 2 > size_ || height + 2 > size_)
        {
            if (size_ < 8192 && width + 2 <= 8192 && height + 2 <= 8192)
            {
                growth_requested_ = true;
            }
            return false;
        }

        bool reused = false;
        if (!transient)
        {
            const auto found =
                std::find_if(free_regions_.begin(), free_regions_.end(), region_fits_predicate{width, height});
            if (found != free_regions_.end())
            {
                out = *found;
                out.width = static_cast<std::uint16_t>(width);
                out.height = static_cast<std::uint16_t>(height);
                out.transient = 0;
                free_regions_.erase(found);
                reused = true;
            }
        }

        if (!reused && !allocate(width, height, transient, out))
        {
            // Both shelves share the atlas pixels. A transient allocation
            // failure must still be recoverable: leaving the atlas in a
            // permanently full state makes shaped/colored runs silently lose
            // glyphs. Grow/reset the atlas (full repaint follows).
            if (size_ < 8192)
            {
                growth_requested_ = true;
            }
            return false;
        }

        out.left = left;
        out.top = top;
        out.transient = transient;
        out.color = no_glyph_color;
        // Atlas regions are sampled with linear filtering and have a one-pixel
        // border. A reused slot can retain alpha from a previous glyph in that
        // border; clear the padding whenever the slot was reused.
        if (transient || reused)
        {
            const auto clear_x = static_cast<std::uint32_t>(out.x - 1);
            const auto clear_y = static_cast<std::uint32_t>(out.y - 1);
            const auto clear_width = width + 2;
            for (std::uint32_t row = 0; row < height + 2; ++row)
            {
                auto *destination = pixels_.data() + static_cast<std::size_t>(clear_y + row) * size_ + clear_x;
                if (row == 0 || row == height + 1)
                {
                    std::fill_n(destination, clear_width, std::uint8_t{0});
                }
                else
                {
                    destination[0] = 0;
                    destination[width + 1] = 0;
                    const auto source = alpha.subspan(static_cast<std::size_t>(row - 1) * width, width);
                    std::copy(source.begin(), source.end(), destination + 1);
                }
            }
        }
        else
        {
            for (std::uint32_t row = 0; row < height; ++row)
            {
                const auto source = alpha.subspan(static_cast<std::size_t>(row) * width, width);
                auto *destination = pixels_.data() + static_cast<std::size_t>(out.y + row) * size_ + out.x;
                std::copy(source.begin(), source.end(), destination);
            }
        }
        dirty_ = true;
        return true;
    }

    [[nodiscard]] std::span<const std::uint8_t> pixels() const noexcept
    {
        return pixels_;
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
    [[nodiscard]] static bool same_region(const atlas_region &left, const atlas_region &right) noexcept
    {
        return left.x == right.x && left.y == right.y && left.width == right.width && left.height == right.height;
    }

    [[nodiscard]] static bool region_fits(const atlas_region &region, std::uint32_t width,
                                          std::uint32_t height) noexcept
    {
        return region.width >= width && region.height >= height;
    }

    struct same_region_predicate final
    {
        const atlas_region &region;

        [[nodiscard]] bool operator()(const atlas_region &value) const noexcept
        {
            return same_region(value, region);
        }
    };

    struct region_fits_predicate final
    {
        std::uint32_t width;
        std::uint32_t height;

        [[nodiscard]] bool operator()(const atlas_region &value) const noexcept
        {
            return region_fits(value, width, height);
        }
    };

    [[nodiscard]] bool allocate(std::uint32_t width, std::uint32_t height, bool transient,
                                atlas_region &region) noexcept
    {
        auto &x = transient ? transient_x_ : shelf_x_;
        auto &y = transient ? transient_y_ : shelf_y_;
        auto &shelf_height = transient ? transient_height_ : shelf_height_;
        const auto limit = transient ? transient_rows_ : size_;

        if (x + width + 2 > size_)
        {
            x = 0;
            y += shelf_height + 2;
            shelf_height = 0;
        }
        if (y + height + 2 > limit)
        {
            return false;
        }

        region = atlas_region{static_cast<std::uint16_t>(x + 1), static_cast<std::uint16_t>(y + 1),
                              static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height)};
        x += width + 2;
        shelf_height = std::max(shelf_height, height);
        return true;
    }

    std::uint32_t size_{};
    std::vector<std::uint8_t> pixels_;
    std::vector<atlas_region> free_regions_;
    std::uint32_t transient_rows_{};
    std::uint32_t shelf_x_{};
    std::uint32_t shelf_y_{};
    std::uint32_t shelf_height_{};
    std::uint32_t transient_x_{};
    std::uint32_t transient_y_{1};
    std::uint32_t transient_height_{};
    bool dirty_{};
    bool reset_requested_{};
    bool growth_requested_{};
};
} // namespace corehost::uitext

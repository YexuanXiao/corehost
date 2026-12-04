#pragma once

#include "glyph_atlas.hpp"

#include "deque.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace corehost::uitext
{
// Frame-local atlas regions. Allocation still belongs to cell_atlas because it
// owns the atlas pixels; this class owns the region lifetime and the common
// reset interface.
class transient_cache
{
  public:
    [[nodiscard]] const atlas_region *add(atlas_region region)
    {
        regions_.push_back(region);
        return &regions_.back();
    }

    [[nodiscard]] const atlas_region *add(glyph_atlas &atlas, std::uint32_t width, std::uint32_t height, int left,
                                          int top, std::span<const std::uint8_t> alpha)
    {
        atlas_region region{};
        if (!atlas.add(width, height, left, top, true, alpha, region))
        {
            return nullptr;
        }
        return add(region);
    }

    void begin_frame() noexcept
    {
        regions_.clear();
    }

    void clear() noexcept
    {
        regions_.clear();
    }

    [[nodiscard]] std::size_t size() const noexcept
    {
        return regions_.size();
    }

  private:
    bizwen::deque<atlas_region> regions_;
};
} // namespace corehost::uitext

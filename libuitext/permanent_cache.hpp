#pragma once

#include "glyph_atlas.hpp"

#include <cstddef>
#include <cstdint>
#include <flat_map>
#include <span>

namespace corehost::uitext
{
// Permanent, unbounded keyed cache. Used by ASCII glyphs, bold ASCII glyphs
// and non-glyph masks that must not be evicted by the shared glyph caches.
template <typename Key>
class permanent_cache
{
  public:
    [[nodiscard]] const atlas_region *find(const Key &key) const
    {
        const auto found = entries_.find(key);
        return found == entries_.end() ? nullptr : &found->second;
    }

    [[nodiscard]] const atlas_region *insert(const Key &key, atlas_region region)
    {
        return &entries_.emplace(key, region).first->second;
    }

    [[nodiscard]] const atlas_region *find_or_add(const Key &key, glyph_atlas &atlas, std::uint32_t width,
                                                  std::uint32_t height, int left, int top,
                                                  std::span<const std::uint8_t> alpha)
    {
        if (const auto *found = find(key))
        {
            return found;
        }
        atlas_region region{};
        if (!atlas.add(width, height, left, top, false, alpha, region))
        {
            return nullptr;
        }
        return insert(key, region);
    }

    void clear() noexcept
    {
        entries_.clear();
    }

    [[nodiscard]] std::size_t size() const noexcept
    {
        return entries_.size();
    }

  private:
    std::flat_map<Key, atlas_region> entries_;
};
} // namespace corehost::uitext

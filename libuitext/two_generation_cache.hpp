#pragma once

#include "glyph_atlas.hpp"

#include <cstddef>
#include <cstdint>
#include <flat_map>
#include <span>

namespace corehost::uitext
{
// Two-generation A/B cache. A is the current generation, B the previous one.
// Lookup prefers A; a B hit is promoted to A. When A is full, B is discarded
// and the generations are swapped.
//
// Evicted regions are deliberately NOT returned to the atlas: row quads cache
// atlas UVs and may still reference them after the cache entry is gone. A later
// insertion could reuse the freed pixels and visibly corrupt those quads.
// Region space is reclaimed only by an explicit atlas reset.
template <typename Key>
class two_generation_cache
{
  public:
    [[nodiscard]] const atlas_region *find(const Key &key)
    {
        if (capacity_ == 0)
        {
            return nullptr;
        }
        if (const auto found = current_.find(key); found != current_.end())
        {
            return &found->second;
        }
        if (const auto found = previous_.find(key); found != previous_.end())
        {
            const auto region = found->second;
            previous_.erase(found);
            if (current_.size() >= capacity_)
            {
                rotate();
            }
            return &current_.emplace(key, region).first->second;
        }
        return nullptr;
    }

    [[nodiscard]] const atlas_region *insert(const Key &key, atlas_region region)
    {
        if (capacity_ == 0)
        {
            return nullptr;
        }
        if (current_.size() >= capacity_)
        {
            rotate();
        }
        return &current_.emplace(key, region).first->second;
    }

    [[nodiscard]] const atlas_region *find_or_add(const Key &key, glyph_atlas &atlas, std::uint32_t width,
                                                  std::uint32_t height, int left, int top,
                                                  std::span<const std::uint8_t> alpha)
    {
        if (const auto *found = find(key))
        {
            return found;
        }
        if (capacity_ == 0)
        {
            return nullptr;
        }
        atlas_region region{};
        if (!atlas.add(width, height, left, top, false, alpha, region))
        {
            return nullptr;
        }
        return insert(key, region);
    }

    // Returns true when both generations were cleared because the new
    // capacity is smaller than an existing generation.
    bool set_capacity(std::size_t capacity) noexcept
    {
        if (capacity == capacity_)
        {
            return false;
        }
        capacity_ = capacity;
        if (current_.size() > capacity || previous_.size() > capacity)
        {
            invalidate();
            return true;
        }
        return false;
    }

    [[nodiscard]] std::size_t capacity() const noexcept
    {
        return capacity_;
    }

    [[nodiscard]] std::size_t size() const noexcept
    {
        return current_.size() + previous_.size();
    }

    [[nodiscard]] std::uint64_t generation() const noexcept
    {
        return generation_;
    }

    void clear() noexcept
    {
        current_.clear();
        previous_.clear();
    }

    // Drops map contents without returning regions to the atlas. Used when the
    // atlas itself is being reset and all region storage is already invalid.
    void invalidate() noexcept
    {
        current_.clear();
        previous_.clear();
    }

  private:
    void rotate()
    {
        ++generation_;
        previous_.clear();
        previous_.swap(current_);
        current_.clear();
    }

    std::flat_map<Key, atlas_region> current_;
    std::flat_map<Key, atlas_region> previous_;
    std::size_t capacity_{};
    std::uint64_t generation_{};
};
} // namespace corehost::uitext

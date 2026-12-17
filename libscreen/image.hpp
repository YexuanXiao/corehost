#pragma once

#include "libinterop/image_geometry.hpp"
#include "utility/raw_buffer.hpp"

#include <algorithm>
#include <compare>
#include <flat_map>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <utility>
#include <vector>

namespace corehost::screen
{

enum class image_layer : std::uint8_t
{
    below = 0,
    replace = 1,
    above = 2,
};

// A cell-sized fragment of an image. Actual pixel storage/decoding belongs to
// the renderer; the screen buffer only needs stable placement metadata.
struct image_pixels
{
    interop::image_dimension width{};
    interop::image_dimension height{};
    utility::raw_byte_vector<std::uint8_t> rgba;
};

struct image_fragment
{
    std::uint32_t image_id{};
    std::uint32_t placement_id{};
    std::uint32_t source_x{};
    std::uint32_t source_y{};
    interop::image_dimension source_width{};
    interop::image_dimension source_height{};
    image_layer layer{image_layer::replace};

    friend constexpr bool operator==(const image_fragment &, const image_fragment &) noexcept = default;
    friend constexpr auto operator<=>(const image_fragment &, const image_fragment &) noexcept = default;
};

class image_table
{
  public:
    [[nodiscard]] std::uint32_t intern(const image_fragment &fragment)
    {
        const auto found = ids_.find(fragment);
        if (found != ids_.end())
        {
            return found->second;
        }

        assert(fragments_.size() < 0x1000000u);

        const auto id = static_cast<std::uint32_t>(fragments_.size());
        fragments_.push_back(fragment);
        ids_.emplace(fragment, id);
        return id;
    }

    [[nodiscard]] const image_fragment &at(std::uint32_t id) const noexcept
    {
        assert(id < fragments_.size());
        return fragments_[id];
    }

    [[nodiscard]] std::size_t size() const noexcept
    {
        return fragments_.size();
    }

    void set_pixels(std::uint32_t image_id, image_pixels pixels)
    {
        bitmaps_.insert_or_assign(image_id, std::move(pixels));
        ++generations_[image_id];
    }

    [[nodiscard]] std::uint64_t generation(std::uint32_t image_id) const noexcept
    {
        const auto found = generations_.find(image_id);
        return found == generations_.end() ? 0 : found->second;
    }

    [[nodiscard]] const image_pixels *pixels(std::uint32_t image_id) const noexcept
    {
        const auto found = bitmaps_.find(image_id);
        return found == bitmaps_.end() ? nullptr : &found->second;
    }

    // Mirrors fragment placement and bitmap generations from source while
    // preserving the fragment-id index contract used by cell references.
    void synchronize_from(const image_table &source)
    {
        if (layout_matches(source))
        {
            update_pixels_from(source);
            return;
        }
        rebuild_from(source);
    }

  private:
    [[nodiscard]] bool layout_matches(const image_table &source) const noexcept
    {
        if (fragments_.size() != source.fragments_.size())
        {
            return false;
        }
        for (std::uint32_t id = 1; id < source.fragments_.size(); ++id)
        {
            if (!(fragments_[id] == source.fragments_[id]))
            {
                return false;
            }
        }
        return true;
    }

    void update_pixels_from(const image_table &source)
    {
        for (std::uint32_t id = 1; id < source.fragments_.size(); ++id)
        {
            const auto &fragment = source.fragments_[id];
            if (generation(fragment.image_id) == source.generation(fragment.image_id))
            {
                continue;
            }
            if (const auto *pixels = source.pixels(fragment.image_id); pixels != nullptr)
            {
                set_pixels(fragment.image_id, *pixels);
            }
        }
    }

    void rebuild_from(const image_table &source)
    {
        *this = image_table{};
        for (std::uint32_t id = 1; id < source.fragments_.size(); ++id)
        {
            const auto &fragment = source.fragments_[id];
            const auto target_id = intern(fragment);
            assert(target_id == id);
            if (const auto *pixels = source.pixels(fragment.image_id); pixels != nullptr)
            {
                set_pixels(fragment.image_id, *pixels);
            }
        }
    }

    utility::raw_byte_vector<image_fragment> fragments_{{}};
    std::flat_map<image_fragment, std::uint32_t> ids_;
    std::flat_map<std::uint32_t, image_pixels> bitmaps_;
    std::flat_map<std::uint32_t, std::uint64_t> generations_;
};

} // namespace corehost::screen

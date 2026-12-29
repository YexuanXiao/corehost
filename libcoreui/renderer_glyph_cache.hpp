#pragma once

#include "libuitext/cell_atlas.hpp"
#include "libuitext/color_cell_atlas.hpp"
#include "libuitext/text_engine.hpp"
#include "libinterop/cell_geometry.hpp"
#include "libinterop/render_geometry.hpp"

#include <cstddef>
#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <span>
#include <string_view>
#include <vector>

namespace corehost::window
{
// Owns the glyph/color atlases and the per-frame image visibility state. The
// worker and quad builder drive it through these operations instead of
// touching atlas containers directly.
class renderer_glyph_cache
{
  public:
    explicit renderer_glyph_cache(uitext::text_engine &text) noexcept : atlas_{text}, color_atlas_{text}
    {
    }

    renderer_glyph_cache(const renderer_glyph_cache &) = delete;
    renderer_glyph_cache &operator=(const renderer_glyph_cache &) = delete;

    void begin_frame() noexcept
    {
        atlas_.begin_frame();
        color_atlas_.begin_frame();
        drawn_images_.clear();
        visible_images_.clear();
    }

    void set_shared_capacity(interop::cell_count cells) noexcept
    {
        atlas_.set_shared_capacity(cells);
    }

    [[nodiscard]] bool needs_reset() const noexcept
    {
        return atlas_.needs_reset();
    }

    [[nodiscard]] std::uint64_t generation() const noexcept
    {
        return atlas_.generation();
    }

    [[nodiscard]] std::uint64_t scalar_cache_generation() const noexcept
    {
        return atlas_.scalar_cache_generation();
    }

    [[nodiscard]] std::uint64_t color_generation() const noexcept
    {
        return color_atlas_.generation();
    }

    [[nodiscard]] std::uint32_t atlas_size() const noexcept
    {
        return atlas_.size();
    }

    [[nodiscard]] std::uint32_t color_atlas_size() const noexcept
    {
        return color_atlas_.size();
    }

    [[nodiscard]] std::span<const std::uint8_t> atlas_pixels() const noexcept
    {
        return atlas_.pixels();
    }

    [[nodiscard]] std::span<const std::uint8_t> color_atlas_pixels() const noexcept
    {
        return color_atlas_.pixels();
    }

    [[nodiscard]] bool atlas_dirty() const noexcept
    {
        return atlas_.dirty();
    }

    [[nodiscard]] bool color_atlas_dirty() const noexcept
    {
        return color_atlas_.dirty();
    }

    void clear_atlas_dirty() noexcept
    {
        atlas_.clear_dirty();
    }

    void clear_color_atlas_dirty() noexcept
    {
        color_atlas_.clear_dirty();
    }

    void mark_dirty() noexcept
    {
        atlas_.mark_dirty();
        color_atlas_.mark_dirty();
    }

    // Drops only GPU-side presence: CPU atlas pixels and source images remain
    // valid, while the next frame re-uploads the atlases and image textures.
    void invalidate_gpu_backing() noexcept
    {
        mark_dirty();
        drawn_images_.clear();
        visible_images_.clear();
        image_generations_.clear();
    }

    void reset() noexcept
    {
        atlas_.reset();
        color_atlas_.reset();
        drawn_images_.clear();
        visible_images_.clear();
        image_generations_.clear();
    }

    [[nodiscard]] const uitext::atlas_region *find_glyph(char16_t scalar,
                                                         uitext::font_style style = uitext::font_style::regular)
    {
        return atlas_.find_or_add(scalar, style);
    }

    [[nodiscard]] const uitext::atlas_region *find_transient(char16_t scalar, uitext::font_style style)
    {
        return atlas_.find_or_add_transient(scalar, style);
    }

    [[nodiscard]] const uitext::atlas_region *find_transient(std::u16string_view text, uitext::font_style style)
    {
        return atlas_.find_or_add_transient(text, style);
    }

    [[nodiscard]] bool find_transient_runs(std::u16string_view text, uitext::font_style style,
                                           std::vector<uitext::atlas_region> &out,
                                           std::span<const uitext::text_color_span> colors = {},
                                           std::span<const uitext::text_cell_span> cells = {})
    {
        return atlas_.find_or_add_transient_runs(text, style, out, colors, cells);
    }

    [[nodiscard]] bool find_row_runs(std::u16string_view text, uitext::font_style style,
                                     std::vector<uitext::atlas_region> &out,
                                     std::span<const uitext::text_color_span> colors = {},
                                     std::span<const uitext::text_cell_span> cells = {}, bool *contains_color = nullptr)
    {
        return atlas_.find_or_add_row_runs(text, style, out, colors, cells, contains_color);
    }

    void release_row_runs(std::span<const uitext::atlas_region> regions) noexcept
    {
        atlas_.release_row_runs(regions);
    }

    [[nodiscard]] const uitext::atlas_region *find_mask(std::uint32_t key, std::uint32_t width, std::uint32_t height,
                                                        std::span<const std::uint8_t> alpha)
    {
        return atlas_.find_or_add_mask(key, width, height, alpha);
    }

    [[nodiscard]] std::span<const uitext::color_atlas_region> find_color(
        std::u16string_view text, std::span<const uitext::text_color_span> colors, std::uint32_t foreground,
        std::span<const uitext::text_cell_span> cells = {})
    {
        return color_atlas_.find_or_add(text, colors, foreground, cells);
    }

    void mark_image_drawn(std::uint32_t image_id)
    {
        drawn_images_.insert(image_id);
    }

    [[nodiscard]] bool image_drawn(std::uint32_t image_id) const
    {
        return drawn_images_.contains(image_id);
    }

    void mark_image_visible(std::uint32_t image_id)
    {
        visible_images_.insert(image_id);
    }

    [[nodiscard]] std::uint64_t image_generation(std::uint32_t image_id) const noexcept
    {
        const auto found = image_generations_.find(image_id);
        return found == image_generations_.end() ? 0 : found->second;
    }

    [[nodiscard]] bool has_image(std::uint32_t image_id) const
    {
        return image_generations_.contains(image_id);
    }

    void set_image_generation(std::uint32_t image_id, std::uint64_t generation)
    {
        image_generations_.insert_or_assign(image_id, generation);
    }

    [[nodiscard]] interop::element_count image_count() const noexcept
    {
        return static_cast<interop::element_count>(image_generations_.size());
    }

    // Removes GPU image textures that were not visible during the last frame.
    template <typename Renderer>
    void prune_images(Renderer &renderer)
    {
        for (auto it = image_generations_.begin(); it != image_generations_.end();)
        {
            if (!visible_images_.contains(it->first))
            {
                renderer.remove_image_texture(it->first);
                it = image_generations_.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

  private:
    uitext::cell_atlas atlas_;
    uitext::color_cell_atlas color_atlas_;
    std::flat_set<std::uint32_t> drawn_images_;
    std::flat_set<std::uint32_t> visible_images_;
    std::flat_map<std::uint32_t, std::uint64_t> image_generations_;
};
} // namespace corehost::window

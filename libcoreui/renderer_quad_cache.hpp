#pragma once

#include "libd3d12ui/d3d12_window_renderer.hpp"
#include "renderer_quad_utils.hpp"
#include "libinterop/render_geometry.hpp"
#include "utility/raw_buffer.hpp"

#include <cstddef>

namespace corehost::window
{
// Owns the per-frame CPU quad lists. Callers append through typed methods so
// the drawing code never touches the renderer's storage directly.
class renderer_quad_cache
{
  public:
    using text_quad = d3d12ui::text_quad;

    void clear() noexcept
    {
        text_.clear();
        color_.clear();
        image_.clear();
    }

    void append_text(const text_quad &quad)
    {
        text_.push_back(quad);
    }

    void append_color(const text_quad &quad)
    {
        color_.push_back(quad);
    }

    void append(const renderer_quad_cache &other)
    {
        text_.reserve(text_.size() + other.text_.size());
        color_.reserve(color_.size() + other.color_.size());
        image_.reserve(image_.size() + other.image_.size());
        text_.append_range(other.text_);
        color_.append_range(other.color_);
        image_.append_range(other.image_);
    }

    void append_image(const d3d12ui::image_quad &quad)
    {
        image_.push_back(quad);
    }

    void add_text_line(interop::render x, interop::render y, interop::render width, interop::render height,
                       config::console_color color, interop::render sample, interop::render alpha) noexcept
    {
        quad_utils::add_line_quad(text_, x, y, width, height, color, sample, alpha);
    }

    void add_text_mask(interop::render x, interop::render y, interop::render width, interop::render height,
                       interop::render u0, interop::render v0, interop::render u1, interop::render v1,
                       config::console_color color, interop::render alpha)
    {
        quad_utils::add_mask_quad(text_, x, y, width, height, u0, v0, u1, v1, color, alpha);
    }

    [[nodiscard]] std::span<const text_quad> text_quads() const noexcept
    {
        return text_;
    }

    [[nodiscard]] std::span<const text_quad> color_quads() const noexcept
    {
        return color_;
    }

    [[nodiscard]] std::span<const d3d12ui::image_quad> image_quads() const noexcept
    {
        return image_;
    }

    [[nodiscard]] interop::element_count text_count() const noexcept
    {
        return static_cast<interop::element_count>(text_.size());
    }

    [[nodiscard]] interop::element_count color_count() const noexcept
    {
        return static_cast<interop::element_count>(color_.size());
    }

    [[nodiscard]] interop::element_count image_count() const noexcept
    {
        return static_cast<interop::element_count>(image_.size());
    }

    void translate_y(interop::render delta) noexcept
    {
        for (auto &quad : text_)
        {
            quad.y += delta;
        }
        for (auto &quad : color_)
        {
            quad.y += delta;
        }
        for (auto &quad : image_)
        {
            quad.quad.y += delta;
        }
    }

  private:
    utility::raw_byte_vector<text_quad> text_;
    utility::raw_byte_vector<text_quad> color_;
    utility::raw_byte_vector<d3d12ui::image_quad> image_;
};
} // namespace corehost::window

#pragma once

#include "d3d12_window_renderer.hpp"
#include "renderer_quad_utils.hpp"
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

    void begin_frame() noexcept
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

    void add_text_line(float x, float y, float width, float height, config::console_color color, float sample,
                       float alpha) noexcept
    {
        quad_utils::add_line_quad(text_, x, y, width, height, color, sample, alpha);
    }

    void add_text_mask(float x, float y, float width, float height, float u0, float v0, float u1, float v1,
                       config::console_color color, float alpha)
    {
        quad_utils::add_mask_quad(text_, x, y, width, height, u0, v0, u1, v1, color, alpha);
    }

    void submit(d3d12ui::d3d12_window_renderer &renderer) const
    {
        renderer.set_text_quads(text_);
        renderer.set_color_text_quads(color_);
        renderer.set_image_quads(image_);
    }

    [[nodiscard]] std::size_t text_count() const noexcept
    {
        return text_.size();
    }

    [[nodiscard]] std::size_t color_count() const noexcept
    {
        return color_.size();
    }

    [[nodiscard]] std::size_t image_count() const noexcept
    {
        return image_.size();
    }

  private:
    utility::raw_byte_vector<text_quad> text_;
    utility::raw_byte_vector<text_quad> color_;
    utility::raw_byte_vector<d3d12ui::image_quad> image_;
};
} // namespace corehost::window

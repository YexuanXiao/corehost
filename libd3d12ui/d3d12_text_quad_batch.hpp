#pragma once

#include "d3d12_pipelines.hpp"
#include "d3d12_quad_types.hpp"

#include <Windows.h>
#include <d3d12.h>

#include <span>
#include <vector>

namespace corehost::d3d12ui
{
class d3d12_text_quad_batch
{
  public:
    d3d12_text_quad_batch() = default;
    d3d12_text_quad_batch(const d3d12_text_quad_batch &) = delete;
    d3d12_text_quad_batch &operator=(const d3d12_text_quad_batch &) = delete;

    void set_text(std::span<const text_quad> quads)
    {
        text_.assign(quads.begin(), quads.end());
    }

    void set_color(std::span<const text_quad> quads)
    {
        color_.assign(quads.begin(), quads.end());
    }

    void draw_text(ID3D12GraphicsCommandList *command_list, UINT width, UINT height, const d3d12_pipelines &pipelines,
                   float contrast, const std::array<float, 4> &gamma_ratios) const
    {
        if (text_.empty())
        {
            return;
        }
        pipelines.bind_text(command_list, contrast, gamma_ratios);
        draw(command_list, width, height, text_);
    }

    void draw_color(ID3D12GraphicsCommandList *command_list, UINT width, UINT height, const d3d12_pipelines &pipelines,
                    float contrast, const std::array<float, 4> &gamma_ratios) const
    {
        if (color_.empty())
        {
            return;
        }
        pipelines.bind_color(command_list, contrast, gamma_ratios);
        draw(command_list, width, height, color_);
    }

    void reset() noexcept
    {
        text_.clear();
        color_.clear();
    }

  private:
    static void draw(ID3D12GraphicsCommandList *command_list, UINT width, UINT height, std::span<const text_quad> quads)
    {
        const auto scale_x = 2.0f / static_cast<float>(width);
        const auto scale_y = 2.0f / static_cast<float>(height);
        for (const auto &quad : quads)
        {
            const float constants[12] = {
                quad.x * scale_x - 1.0f,
                1.0f - quad.y * scale_y,
                quad.width * scale_x,
                -quad.height * scale_y,
                quad.u0,
                quad.v0,
                quad.u1,
                quad.v1,
                quad.r,
                quad.g,
                quad.b,
                quad.a,
            };
            command_list->SetGraphicsRoot32BitConstants(0, 12, constants, 0);
            command_list->DrawInstanced(4, 1, 0, 0);
        }
    }

    std::vector<text_quad> text_;
    std::vector<text_quad> color_;
};
} // namespace corehost::d3d12ui

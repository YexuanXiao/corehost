#pragma once

#include "d3d12_pipelines.hpp"
#include "d3d12_quad_types.hpp"
#include "utility/log.hpp"

#include <Windows.h>
#include <d3d12.h>

#include <array>
#include <chrono>
#include <span>

namespace corehost::d3d12ui
{
inline void draw_text_quads(ID3D12GraphicsCommandList *command_list, UINT width, UINT height,
                            const d3d12_pipelines &pipelines, std::span<const text_quad> quads, float contrast,
                            const std::array<float, 4> &gamma_ratios)
{
    if (quads.empty())
    {
        return;
    }

#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
    const auto draw_start = std::chrono::steady_clock::now();
#endif
    pipelines.bind_text(command_list, contrast, gamma_ratios);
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
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
    const auto draw_ms =
        std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - draw_start).count();
    LOG2("text quad batch count=%zu ms=%.3f", quads.size(), draw_ms);
#endif
}

inline void draw_color_quads(ID3D12GraphicsCommandList *command_list, UINT width, UINT height,
                             const d3d12_pipelines &pipelines, std::span<const text_quad> quads, float contrast,
                             const std::array<float, 4> &gamma_ratios)
{
    if (quads.empty())
    {
        return;
    }

#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
    const auto draw_start = std::chrono::steady_clock::now();
#endif
    pipelines.bind_color(command_list, contrast, gamma_ratios);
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
#if COREHOST_LOG_LEVEL >= 1 && !defined(COREHOST_DISABLE_LOG)
    const auto draw_ms =
        std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - draw_start).count();
    LOG2("color quad batch count=%zu ms=%.3f", quads.size(), draw_ms);
#endif
}
} // namespace corehost::d3d12ui

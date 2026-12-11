#pragma once

#include "libd3d12ui/d3d12_window_renderer.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "utility/log.hpp"

#include <array>
#include <span>

namespace corehost::window::renderer_atlas_submit
{
// 设备丢失不在这里探测：set_text_texture 等上传操作在设备失效时自然失败，
// present() 的 check_result 会把它归类成 device_lost，由渲染线程既有的
// recover_device 路径重建整套设备。提前查 GetDeviceRemovedReason 只能跳过一次
// 上传，却会顺带跳过 prune_images，让图片表在恢复后晚清理。
inline d3d12ui::device_result submit(d3d12ui::d3d12_window_renderer &renderer, renderer_glyph_cache &glyphs,
                                     const renderer_quad_cache &content, const renderer_quad_cache &scrollbar,
                                     const renderer_quad_cache &cursor)
{
    if (glyphs.atlas_dirty())
    {
        if (const auto result = renderer.set_text_texture(
                glyphs.atlas_pixels(), interop::texture_extent{glyphs.atlas_size(), glyphs.atlas_size()});
            result != d3d12ui::device_result::success)
        {
            return result;
        }
        glyphs.clear_atlas_dirty();
    }

    constexpr auto layer_count = d3d12ui::d3d12_window_renderer::quad_layer_count;
    const std::array<std::span<const renderer_quad_cache::text_quad>, layer_count> text_layers{
        content.text_quads(), scrollbar.text_quads(), cursor.text_quads()};
    const std::array<std::span<const renderer_quad_cache::text_quad>, layer_count> color_layers{
        content.color_quads(), scrollbar.color_quads(), cursor.color_quads()};
    const std::array<std::span<const d3d12ui::image_quad>, layer_count> image_layers{
        content.image_quads(), scrollbar.image_quads(), cursor.image_quads()};
    renderer.set_quad_layers(text_layers, color_layers, image_layers);

    if (glyphs.color_atlas_dirty())
    {
        if (const auto result = renderer.set_color_text_texture(
                glyphs.color_atlas_pixels(),
                interop::texture_extent{glyphs.color_atlas_size(), glyphs.color_atlas_size()});
            result != d3d12ui::device_result::success)
        {
            return result;
        }
        glyphs.clear_color_atlas_dirty();
    }

    glyphs.prune_images(renderer);
    LOG2("image cache textures=%zu quads=%zu", glyphs.image_count(), content.text_quads().size());
    return d3d12ui::device_result::success;
}
} // namespace corehost::window::renderer_atlas_submit

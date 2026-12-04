#pragma once

#include "d3d12_window_renderer.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "utility/log.hpp"

namespace corehost::window::renderer_atlas_submit
{
// 设备丢失不在这里探测：set_text_texture 等上传操作在设备失效时自然失败，
// present() 的 check_result 会把它归类成 device_lost，由渲染线程既有的
// recover_device 路径重建整套设备。提前查 GetDeviceRemovedReason 只能跳过一次
// 上传，却会顺带跳过 prune_images，让图片表在恢复后晚清理。
inline void submit(d3d12ui::d3d12_window_renderer &renderer, renderer_glyph_cache &glyphs, renderer_quad_cache &quads)
{
    if (glyphs.atlas_dirty())
    {
        renderer.set_text_texture(glyphs.atlas_pixels(), glyphs.atlas_size(), glyphs.atlas_size());
        glyphs.clear_atlas_dirty();
    }
    quads.submit(renderer);

    if (glyphs.color_atlas_dirty())
    {
        renderer.set_color_text_texture(glyphs.color_atlas_pixels(), glyphs.color_atlas_size(),
                                        glyphs.color_atlas_size());
        glyphs.clear_color_atlas_dirty();
    }

    glyphs.prune_images(renderer);
    LOG2("image cache textures=%zu quads=%zu", glyphs.image_count(), quads.image_count());
}
} // namespace corehost::window::renderer_atlas_submit

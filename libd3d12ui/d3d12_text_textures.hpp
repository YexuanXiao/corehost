#pragma once

#include "d3d12_pipelines.hpp"
#include "d3d12_command_context.hpp"
#include "d3d12_texture_upload.hpp"
#include "libinterop/image_geometry.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include <cstdint>
#include <span>

namespace corehost::d3d12ui
{
// Uploads and owns the grayscale text atlas and the colored text atlas.
// The upload path is intentionally shared so both formats use the same
// staging-buffer and command-list sequence.
// 持有灰度与彩色两张文本图集纹理，并提供共用的上传路径（同一个 staging
// buffer + command list 序列）。它是纹理所有者，不做命中判断。
class d3d12_text_textures
{
  public:
    d3d12_text_textures() = default;
    d3d12_text_textures(const d3d12_text_textures &) = delete;
    d3d12_text_textures &operator=(const d3d12_text_textures &) = delete;

    device_result upload_text(ID3D12Device *device, d3d12_command_context &commands, d3d12_texture_uploader &uploader,
                              d3d12_pipelines &pipelines, std::span<const std::uint8_t> alpha,
                              interop::texture_extent size)
    {
        if (size.width == 0 || size.height == 0 ||
            alpha.size() < static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height))
        {
            return device_result::failed;
        }
        bool reused = false;
        const auto result =
            uploader.upload(device, commands, DXGI_FORMAT_R8_UNORM, 1, alpha, size, text_texture_, reused);
        if (result != device_result::success)
        {
            return result;
        }
        if (!reused)
        {
            pipelines.write_text_srv(text_texture_.get());
        }
        return device_result::success;
    }

    device_result upload_color(ID3D12Device *device, d3d12_command_context &commands, d3d12_texture_uploader &uploader,
                               d3d12_pipelines &pipelines, std::span<const std::uint8_t> rgba,
                               interop::texture_extent size)
    {
        if (size.width == 0 || size.height == 0 ||
            rgba.size() < static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height) * 4)
        {
            return device_result::failed;
        }
        bool reused = false;
        const auto result =
            uploader.upload(device, commands, DXGI_FORMAT_R8G8B8A8_UNORM, 4, rgba, size, color_texture_, reused);
        if (result != device_result::success)
        {
            return result;
        }
        if (!reused)
        {
            pipelines.write_color_srv(color_texture_.get());
        }
        return device_result::success;
    }

    void reset() noexcept
    {
        text_texture_ = {};
        color_texture_ = {};
    }

  private:
    winrt::com_ptr<ID3D12Resource> text_texture_;
    winrt::com_ptr<ID3D12Resource> color_texture_;
};
} // namespace corehost::d3d12ui

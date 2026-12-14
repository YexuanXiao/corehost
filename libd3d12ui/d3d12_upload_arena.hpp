#pragma once

#include "d3d12_result.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace corehost::d3d12ui
{
// Frame-scoped upload heap. Allocations are bump-allocated into persistent
// mapped memory. A growth retires the old buffer until the next frame begins;
// the frame context waits its fence first, so its GPU addresses stay valid for
// the frame that allocated them.
class d3d12_upload_arena final
{
  public:
    struct allocation
    {
        ID3D12Resource *resource{};
        std::uint8_t *mapped{};
        D3D12_GPU_VIRTUAL_ADDRESS gpu_address{};
        std::uint64_t offset{};
        std::size_t size{};
    };

    d3d12_upload_arena() = default;
    d3d12_upload_arena(const d3d12_upload_arena &) = delete;
    d3d12_upload_arena &operator=(const d3d12_upload_arena &) = delete;

    ~d3d12_upload_arena()
    {
        reset();
    }

    device_result initialize(ID3D12Device *device)
    {
        assert(device != nullptr);
        device_ = device;
        return device_result::success;
    }

    void begin_frame() noexcept
    {
        assert(device_ != nullptr);
        // The caller has already waited for the previous frame's fence.
        release_retired();
        offset_ = 0;
    }

    device_result allocate(std::size_t bytes, std::size_t alignment, allocation &result)
    {
        assert(bytes != 0);
        assert(alignment != 0 && (alignment & (alignment - 1)) == 0);
        const auto aligned = align_up(offset_, alignment);
        if (!current_.resource || aligned > current_.capacity || bytes > current_.capacity - aligned)
        {
            if (const auto status = grow(bytes, alignment); status != device_result::success)
            {
                return status;
            }
        }
        const auto offset = align_up(offset_, alignment);
        assert(offset <= current_.capacity && bytes <= current_.capacity - offset);
        result.resource = current_.resource.get();
        result.mapped = current_.mapped + offset;
        result.gpu_address = current_.resource->GetGPUVirtualAddress() + offset;
        result.offset = offset;
        result.size = bytes;
        offset_ = offset + bytes;
        return device_result::success;
    }

    void reset() noexcept
    {
        release_retired();
        if (current_.resource && current_.mapped != nullptr)
        {
            current_.resource->Unmap(0, nullptr);
        }
        current_ = {};
        offset_ = 0;
        device_ = nullptr;
    }

  private:
    struct buffer
    {
        winrt::com_ptr<ID3D12Resource> resource;
        std::uint8_t *mapped{};
        std::size_t capacity{};
    };

    [[nodiscard]] static std::size_t align_up(std::size_t value, std::size_t alignment) noexcept
    {
        return (value + alignment - 1) & ~(alignment - 1);
    }

    device_result grow(std::size_t bytes, std::size_t alignment)
    {
        assert(device_ != nullptr);
        const auto minimum = std::max<std::size_t>(bytes, alignment);
        const auto capacity = std::max<std::size_t>(minimum, std::max<std::size_t>(256 * 1024, current_.capacity * 2));
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = capacity;
        desc.Height = 1;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        buffer replacement;
        if (const auto result = check_result(
                device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ,
                                                 nullptr, IID_PPV_ARGS(replacement.resource.put())));
            result != device_result::success)
        {
            return result;
        }
        void *mapped = nullptr;
        if (const auto result = check_result(replacement.resource->Map(0, nullptr, &mapped));
            result != device_result::success)
        {
            return result;
        }
        replacement.mapped = static_cast<std::uint8_t *>(mapped);
        replacement.capacity = capacity;
        if (current_.resource)
        {
            retired_.push_back(std::move(current_));
        }
        current_ = std::move(replacement);
        offset_ = 0;
        return device_result::success;
    }

    void release_retired() noexcept
    {
        for (auto &buffer : retired_)
        {
            if (buffer.resource && buffer.mapped != nullptr)
            {
                buffer.resource->Unmap(0, nullptr);
            }
        }
        retired_.clear();
    }

    ID3D12Device *device_{};
    buffer current_;
    std::vector<buffer> retired_;
    std::size_t offset_{};
};
} // namespace corehost::d3d12ui

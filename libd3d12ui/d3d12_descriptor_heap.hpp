#pragma once

#include "d3d12_result.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include <cassert>
#include <cstdint>

namespace corehost::d3d12ui
{
// Owns one D3D12 descriptor heap. View creation and slot policy remain with
// the resource owners and d3d12_descriptor_allocator respectively.
class d3d12_descriptor_heap final
{
  public:
    d3d12_descriptor_heap() = default;
    d3d12_descriptor_heap(const d3d12_descriptor_heap &) = delete;
    d3d12_descriptor_heap &operator=(const d3d12_descriptor_heap &) = delete;

    device_result initialize(ID3D12Device *device, D3D12_DESCRIPTOR_HEAP_TYPE type, UINT capacity, bool shader_visible)
    {
        assert(device != nullptr);
        assert(capacity != 0);
        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.Type = type;
        desc.NumDescriptors = capacity;
        desc.Flags = shader_visible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        if (const auto result = check_result(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(heap_.put())));
            result != device_result::success)
        {
            return result;
        }
        increment_ = device->GetDescriptorHandleIncrementSize(type);
        capacity_ = capacity;
        return device_result::success;
    }

    [[nodiscard]] ID3D12DescriptorHeap *get() noexcept
    {
        return heap_.get();
    }

    [[nodiscard]] UINT increment() const noexcept
    {
        return increment_;
    }

    [[nodiscard]] UINT capacity() const noexcept
    {
        return capacity_;
    }

    [[nodiscard]] D3D12_CPU_DESCRIPTOR_HANDLE cpu_handle(UINT index) const noexcept
    {
        assert(heap_ != nullptr && index < capacity_);
        auto handle = heap_->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += static_cast<SIZE_T>(index) * increment_;
        return handle;
    }

    [[nodiscard]] D3D12_GPU_DESCRIPTOR_HANDLE gpu_handle(UINT index) const noexcept
    {
        assert(heap_ != nullptr && index < capacity_);
        auto handle = heap_->GetGPUDescriptorHandleForHeapStart();
        handle.ptr += static_cast<SIZE_T>(index) * increment_;
        return handle;
    }

    void reset() noexcept
    {
        heap_ = {};
        increment_ = 0;
        capacity_ = 0;
    }

  private:
    winrt::com_ptr<ID3D12DescriptorHeap> heap_;
    UINT increment_{};
    UINT capacity_{};
};
} // namespace corehost::d3d12ui

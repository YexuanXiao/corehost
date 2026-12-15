#pragma once

#include "d3d12_descriptor_heap.hpp"

#include <Windows.h>
#include <d3d12.h>

#include <cassert>
#include <cstdint>
#include <vector>

namespace corehost::d3d12ui
{
// Allocates SRV slots from a d3d12_descriptor_heap. The allocator owns no
// views; callers write the descriptor after receiving an index.
class d3d12_descriptor_allocator final
{
  public:
    d3d12_descriptor_allocator() = default;
    d3d12_descriptor_allocator(const d3d12_descriptor_allocator &) = delete;
    d3d12_descriptor_allocator &operator=(const d3d12_descriptor_allocator &) = delete;

    void initialize(const d3d12_descriptor_heap &heap) noexcept
    {
        capacity_ = heap.capacity();
        next_ = 0;
        free_.clear();
    }

    [[nodiscard]] bool allocate(UINT &index)
    {
        if (!free_.empty())
        {
            index = free_.back();
            free_.pop_back();
            return true;
        }
        if (next_ >= capacity_)
        {
            return false;
        }
        index = next_++;
        return true;
    }

    void release(UINT index) noexcept
    {
        assert(index < capacity_);
        free_.push_back(index);
    }

    void reset() noexcept
    {
        free_.clear();
        next_ = 0;
        capacity_ = 0;
    }

  private:
    UINT capacity_{};
    UINT next_{};
    std::vector<UINT> free_;
};
} // namespace corehost::d3d12ui

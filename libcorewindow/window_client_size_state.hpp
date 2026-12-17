#pragma once

#include "libinterop/window_geometry.hpp"

#include <Windows.h>

#include <atomic>
#include <cstdint>

namespace corehost::window
{
// Owns the packed client-size value published by WM_SIZE/WM_DPICHANGED and
// read by the app's window-source snapshot callers.
class window_client_size_state
{
  public:
    void set(interop::window_extent size) noexcept
    {
        packed_.store(interop::pack_window_extent(size), std::memory_order_relaxed);
    }

    [[nodiscard]] interop::window_extent extent() const noexcept
    {
        return interop::unpack_window_extent(packed_.load(std::memory_order_relaxed));
    }

    [[nodiscard]] SIZE get() const noexcept
    {
        const auto size = extent();
        return SIZE{static_cast<LONG>(size.width), static_cast<LONG>(size.height)};
    }

  private:
    std::atomic<std::uint32_t> packed_{};
};
} // namespace corehost::window

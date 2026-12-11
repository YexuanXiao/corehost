#pragma once

#include "win32/event.hpp"
#include "win32/thread.hpp"

#include <Windows.h>

#include <atomic>
#include <memory>

namespace corehost::window
{
// Owns the renderer thread and its wake/stop/grid events.
class renderer_thread_host
{
  public:
    renderer_thread_host() = default;
    renderer_thread_host(const renderer_thread_host &) = delete;
    renderer_thread_host &operator=(const renderer_thread_host &) = delete;

    void start(DWORD(WINAPI *entry)(LPVOID), void *context)
    {
        assert(!thread_.valid());
        thread_ = win32::basic_thread{entry, context, {.name = u"corehost-window-render"}};
    }

    void stop_and_join() noexcept
    {
        assert(thread_.valid());
        stop_requested_.store(true, std::memory_order_relaxed);
        stop_event_.set();
        thread_.join();
        thread_ = {};
    }

    [[nodiscard]] bool stop_requested() const noexcept
    {
        return stop_requested_.load(std::memory_order_relaxed);
    }

    void request_stop() noexcept
    {
        stop_requested_.store(true, std::memory_order_relaxed);
        stop_event_.set();
    }

    void wake() noexcept
    {
        wake_event_.set();
    }

    void notify_grid() noexcept
    {
        grid_event_.set();
    }

    [[nodiscard]] win32::event_view grid_view() noexcept
    {
        return grid_event_.view();
    }

    [[nodiscard]] win32::event_view stop_event() noexcept
    {
        return stop_event_.view();
    }

    [[nodiscard]] win32::event_view wake_event() noexcept
    {
        return wake_event_.view();
    }

    [[nodiscard]] win32::event_view grid_event() noexcept
    {
        return grid_event_.view();
    }

  private:
    win32::event stop_event_{win32::create_tag, true, false};
    win32::event wake_event_{win32::create_tag, false, false};
    win32::event grid_event_{win32::create_tag, false, false};
    std::atomic_bool stop_requested_{};
    win32::basic_thread thread_;
};
} // namespace corehost::window

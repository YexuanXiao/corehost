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

    ~renderer_thread_host()
    {
        stop();
    }

    void start(DWORD(WINAPI *entry)(LPVOID), void *context)
    {
        if (thread_.valid())
            return;
        thread_ = win32::basic_thread{entry, context, {.name = u"corehost-window-render"}};
    }

    void stop() noexcept
    {
        if (!thread_.valid())
            return;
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

    [[nodiscard]] win32::handle_view grid_view() noexcept
    {
        return grid_event_.view();
    }

    [[nodiscard]] win32::event &stop_event() noexcept
    {
        return stop_event_;
    }

    [[nodiscard]] win32::event &wake_event() noexcept
    {
        return wake_event_;
    }

    [[nodiscard]] win32::event &grid_event() noexcept
    {
        return grid_event_;
    }

  private:
    win32::basic_thread thread_;
    win32::event stop_event_{win32::create_tag, true, false};
    win32::event wake_event_{win32::create_tag, false, false};
    win32::event grid_event_{win32::create_tag, false, false};
    std::atomic_bool stop_requested_{};
};
} // namespace corehost::window

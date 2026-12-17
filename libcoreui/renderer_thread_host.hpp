#pragma once

#include "win32/event.hpp"
#include "win32/thread.hpp"
#include "common/win32/composition_clock.hpp"
#include "common/win32/wait.hpp"
#include "common/utility/log.hpp"
#include "libinterop/render_geometry.hpp"

#include <Windows.h>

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
        stop_event_.set();
        thread_.join();
        thread_ = {};
    }

    void request_stop() noexcept
    {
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

    // Waits for stop/wake/damage or, during scrollbar animation, the compositor
    // clock. Returns true when the renderer should stop.
    [[nodiscard]] bool wait_for_next_frame(DWORD timeout, bool animation_active, win32::event_view damage_event,
                                           bool &clock_driven, bool &damage_pending) noexcept
    {
        damage_pending = false;
        const auto damage_is_signaled = [&]() { return win32::wait_one(damage_event, 0).signaled(); };
        if (animation_active)
        {
            const auto result = win32::wait_for_compositor_clock(stop_event(), wake_event(), damage_event, INFINITE);
            constexpr interop::wait_handle_count animation_handles = 3;
            if (win32::compositor_tick(result, animation_handles))
            {
                clock_driven = true;
                damage_pending = damage_is_signaled();
                return false;
            }
            clock_driven = false;
            if (result.signaled() && result.index == 2)
            {
                damage_pending = true;
            }
            else if (result.signaled() && result.index == 1)
            {
                damage_pending = damage_is_signaled();
            }
            return result.abandoned() || (result.signaled() && result.index == 0);
        }
        clock_driven = false;
        const auto wait = win32::wait_any(stop_event(), wake_event(), damage_event, timeout);
        if (wait.signaled() && wait.index == 2)
        {
            damage_pending = true;
        }
        else if (wait.signaled() && wait.index == 1)
        {
            damage_pending = damage_is_signaled();
        }
        return wait.abandoned() || (wait.signaled() && wait.index == 0);
    }

    [[nodiscard]] bool wait_for_refresh() noexcept
    {
        constexpr interop::wait_handle_count refresh_handles = 1;
        const auto result = win32::wait_for_compositor_clock(stop_event(), INFINITE);
        if (win32::compositor_tick(result, refresh_handles))
        {
            LOG2("refresh aligned");
            return false;
        }
        return result.abandoned() || (result.signaled() && result.index == 0);
    }

  private:
    win32::event stop_event_{win32::create_tag, true, false};
    win32::event wake_event_{win32::create_tag, false, false};
    win32::event grid_event_{win32::create_tag, false, false};
    win32::basic_thread thread_;
};
} // namespace corehost::window

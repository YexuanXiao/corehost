#pragma once

#include "libcoreio/condrv_objects.hpp"
#include "libcoreio/console_ctrl.hpp"
#include "utility/log.hpp"
#include "win32/handle.hpp"

#include <Windows.h>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace corehost::window
{

// Control-event sink for a window that owns the console directly. The event is
// delivered to the client process by user32!ConsoleControl(ConsoleEndTask).
class local_console_control
{
  public:
    // The span is read under the console lock or copied into a snapshot taken
    // under it; this call may block in user32!ConsoleControl.
    void deliver(std::span<const std::int32_t> processes, DWORD event, HWND window) const noexcept
    {
        delivery_.deliver_to_processes(processes, event, window);
    }

    void deliver(DWORD process, DWORD event, HWND window) const noexcept
    {
        delivery_.deliver(process, event, window);
    }

  private:
    coreio::ctrl_delivery delivery_;
};

// Control-event sink for a COM window handoff. The inbox console host still
// owns control-event routing, so the event must travel over the handoff signal
// pipe in the HostSignals wire format. The handle is owned here; there is no
// empty-handle mode.
class handoff_console_control
{
  public:
    explicit handoff_console_control(win32::handle signal) noexcept : signal_{std::move(signal)}
    {
        assert(signal_.valid());
    }

    // The span is read under the console lock or copied into a snapshot taken
    // under it; callers that must avoid blocking pass a snapshot.
    void deliver(std::span<const std::int32_t> processes, DWORD event, HWND) const noexcept
    {
        // ConsoleEndTask is addressed per client process, so each process needs
        // its own CONSOLEENDTASKDATA packet. One WriteFile per complete message
        // also keeps the HostSignals stream framing explicit.
        for (const auto process : processes)
        {
            deliver(static_cast<DWORD>(process), event, nullptr);
        }
    }

    void deliver(DWORD process, DWORD event, HWND) const noexcept
    {
        if (!coreio::write_end_task_packet(signal_.get(), process, event))
        {
            LOG2("control signal write failed process=%lu event=%u error=%u", process, event, ::GetLastError());
            return;
        }
        LOG2("control signal wrote process=%lu event=%u", process, event);
    }

  private:
    win32::handle signal_;
};

// 运行时控制事件路由。Control 在模板装配时选定（本地 ConsoleControl 或
// handoff 信号管道），这里不再用运行期字段判断实现类型。
template <typename Control>
class window_console_control_route
{
  public:
    window_console_control_route(Control &control, coreio::window_endpoint &window) noexcept
        : control_{control}, window_{window}
    {
    }

    void deliver(DWORD process, DWORD event) noexcept
    {
        control_.deliver(process, event, reinterpret_cast<HWND>(window_.hwnd));
    }

  private:
    Control &control_;
    coreio::window_endpoint &window_;
};

} // namespace corehost::window

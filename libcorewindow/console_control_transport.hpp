#pragma once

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
        coreio::ctrl_delivery delivery;
        delivery.deliver_to_processes(processes, event, window);
    }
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
            const auto packet = coreio::make_end_task_packet(static_cast<DWORD>(process), event);
            DWORD written = 0;
            if (::WriteFile(signal_.get(), packet.data(), static_cast<DWORD>(packet.size()), &written, nullptr) ==
                    FALSE ||
                written != packet.size())
            {
                LOG2("control signal write failed process=%d event=%u error=%u written=%u", process, event,
                     ::GetLastError(), written);
                continue;
            }
            LOG2("control signal wrote process=%d event=%u", process, event);
        }
    }

  private:
    win32::handle signal_;
};

} // namespace corehost::window

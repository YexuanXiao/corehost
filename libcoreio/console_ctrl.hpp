#pragma once

#include "ntapi/consolecontrol.hpp"
#include "ntapi/conwinuserrefs.h"
#include "process_registry.hpp"

#include <Windows.h>

#include <cassert>
#include <cstdlib>
#include <cstdint>
#include <cstddef>
#include <array>
#include <cstring>

namespace corehost::coreio
{

inline constexpr ULONG console_ctrl_c_flag = 0x00000001;
inline constexpr ULONG console_ctrl_break_flag = 0x00000002;
inline constexpr ULONG console_ctrl_close_flag = 0x00000004;

inline ULONG console_ctrl_flags(DWORD event) noexcept
{
    switch (event)
    {
    case CTRL_BREAK_EVENT:
        return console_ctrl_break_flag;
    case CTRL_CLOSE_EVENT:
        return console_ctrl_close_flag;
    default:
        return console_ctrl_c_flag;
    }
}

// HostSignals / defterm control pipe wire format: one CONSOLECONTROL code byte
// followed by CONSOLEENDTASKDATA (dwSize, ProcessId, ConsoleEventCode,
// ConsoleFlags). Keep the packing in one place so the writer and the reader
// cannot drift.
[[nodiscard]] inline std::array<std::byte, 1 + sizeof(CONSOLEENDTASKDATA)> make_end_task_packet(DWORD process,
                                                                                                DWORD event) noexcept
{
    CONSOLEENDTASKDATA data{};
    data.dwSize = sizeof(data);
    data.ProcessId = process;
    data.ConsoleEventCode = event;
    data.ConsoleFlags = console_ctrl_flags(event);
    std::array<std::byte, 1 + sizeof(data)> packet{};
    packet[0] = static_cast<std::byte>(ConsoleEndTask);
    std::memcpy(packet.data() + 1, &data, sizeof(data));
    return packet;
}

// Delivers a console control event to one client process through
// user32!ConsoleControl(ConsoleEndTask).
class ctrl_delivery
{
  public:
    ctrl_delivery() : control_{resolve_console_control()}
    {
        assert(control_ != nullptr);
    }

    void deliver(DWORD pid, DWORD event, HWND hwnd = nullptr) const noexcept
    {
        CONSOLEENDTASK task{};
        task.ProcessId = ULongToHandle(pid);
        task.hwnd = hwnd;
        task.ConsoleEventCode = event;
        task.ConsoleFlags = console_ctrl_flags(event);
        (void)control_(ConsoleEndTask, &task, sizeof(task));
    }

    // 把事件投递给注册表里的每个客户端。调用方原本各写一遍同一个循环
    // （后台进程、窗口模式、ConPTY 各一处），语义完全一样，收到这里统一。
    void deliver_to_all(const process_registry &processes, DWORD event, HWND hwnd = nullptr) const noexcept
    {
        for (const auto process : processes.processes())
        {
            deliver(static_cast<DWORD>(process), event, hwnd);
        }
    }

  private:
    PFN_ConsoleControl control_{};
};

} // namespace corehost::coreio

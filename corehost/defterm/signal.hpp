// ── defterm/signal.hpp ────────────────────────────────────
// Ctrl+C / Break / Close 信号管道转发
//
// COM 移交后, 按键事件 (Ctrl+C / Ctrl+Break / 关闭按钮) 实际发生在
// 终端窗口中——但控制台子系统 (CSRSS) 需要被通知才能生成控制台事件
// (CTRL_C_EVENT 等) 并发送给客户端进程。
//
// 信号通道:
//   键盘 → WT 窗口 → 写入信号管道 → corehost 信号线程阻塞读取 →
//   user32!ConsoleControl → CSRSS → 客户端进程
//
// 由独立信号线程从管道阻塞读取并转发；管道断开时置位 closed_event，
// handoff 等待循环据此退出。
//
// 协议（与 WT 的 RemoteConsoleControl/HostSignals 一致，code 值等同
// CONSOLECONTROL 枚举）:
//   code=1 NotifyApp      {u32 size, u32 processId}
//   code=5 SetForeground  {u32 size, u32 processId, bool}（新 WT 不再发送）
//   code=7 EndTask        {u32 size, u32 processId, u32 eventType, u32 ctrlFlags}
//
// 读取策略：先读 1 字节 code，再读 4 字节 dwSize，最后按 dwSize 精确
// 读取 payload，每次 ReadFile 的请求长度都与消息一致，不会多读。写端
// （WT RemoteConsoleControl）每次 WriteFile 原子写入一条完整消息，因此
// 管道里要么没有数据，要么至少有一条完整消息：每次 ReadFile 必然读满
// 请求的字节数，读不满、未知 code 或畸形 dwSize 都是协议损坏，抛出
// 异常由入口统一处理后退出程序（官方 conhost 抛 E_UNEXPECTED/
// E_ILLEGAL_METHOD_CALL 后崩溃，行为一致）。
//
// 读取是阻塞的：没有消息时线程不唤醒（见 doc/design/0001）。

#pragma once
#include <windows.h>
#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include "ntapi/conwinuserrefs.h"
#include "ntapi/consolecontrol.hpp"
#include "utility/log.hpp"
#include "win32/cancellable_read.hpp"
#include "win32/error.hpp"
#include "win32/handle.hpp"
#include "win32/thread.hpp"
#include "win32/wait.hpp"

namespace corehost::defterm
{

static_assert(sizeof(CONSOLENOTIFYAPPDATA) == 8);
static_assert(sizeof(CONSOLESETFOREGROUNDDATA) == 12);
static_assert(sizeof(CONSOLEENDTASKDATA) == 16);

// 手递手（defterm）阶段的信号转发线程：阻塞读取终端写入的
// Ctrl+C/Break/Close 消息并转发到 CSRSS。消息格式为 1 字节 code +
// 4 字节 dwSize + dwSize 字节 payload；读取按 code → dwSize → payload
// 分阶段精确推进。管道断开时置位 closed_event。
class console_control_thread
{
  public:
    console_control_thread(win32::handle_view pipe, win32::handle_view closed_event)
        : _console_control{resolve_console_control()}, _reader{pipe}, _closed_event{closed_event}
    {
    }

    console_control_thread(const console_control_thread &) = delete;
    console_control_thread &operator=(const console_control_thread &) = delete;

    void start()
    {
        _thread = win32::basic_thread{&console_control_thread::entry, this, {.name = u"corehost-handoff-signal"}};
    }

    void stop_and_join()
    {
        assert(_thread.valid());
        _reader.request_stop();
        _reader.wait_for_exit(_thread);
        _thread.join();
    }

  private:
    static DWORD WINAPI entry(LPVOID self)
    {
        static_cast<console_control_thread *>(self)->run();
        return 0;
    }

    void run()
    {
        LOG("console_control_thread: enter");
        while (read_and_forward(_reader))
        {
        }

        // 管道断开（或停止请求）：唤醒 handoff 等待方。
        if (::SetEvent(_closed_event.get()) == FALSE)
            win32::throw_last_error();
        LOG("console_control_thread: exit");
    }

    // 由 code 确定结构体最小长度。未知 code 返回 0，调用方按协议损坏退出。
    static size_t min_payload_for(CONSOLECONTROL code) noexcept
    {
        switch (code)
        {
        case ConsoleNotifyConsoleApplication:
            return sizeof(CONSOLENOTIFYAPPDATA);
        case ConsoleSetForeground:
            return sizeof(CONSOLESETFOREGROUNDDATA);
        case ConsoleEndTask:
            return sizeof(CONSOLEENDTASKDATA);
        default:
            return 0;
        }
    }

    // 阻塞读取一条完整消息并转发。返回 false 表示管道断开或读被取消。
    [[nodiscard]] bool read_and_forward(win32::cancellable_read &reader)
    {
        // ── 阶段 1: 精确读 1 字节 code ──
        std::byte code_byte{};
        DWORD read = 0;
        auto status = reader.read_exact(std::span{&code_byte, size_t{1}}, read);
        if (status != win32::cancellable_read::status::data)
            return false;

        const auto code = static_cast<CONSOLECONTROL>(code_byte);
        const auto min_payload = min_payload_for(code);
        if (min_payload == 0)
        {
            LOG("console_control_thread: unknown code=%u; protocol corrupted", static_cast<unsigned>(code));
            win32::throw_last_error(win32::error::invalid_state);
        }

        // ── 阶段 2: 精确读 4 字节 dwSize ──
        DWORD dw_size = 0;
        status = reader.read_exact(std::span{reinterpret_cast<std::byte *>(&dw_size), size_t{4}}, read);
        if (status == win32::cancellable_read::status::cancelled)
            return false;
        if (status != win32::cancellable_read::status::data)
        {
            LOG("console_control_thread: partial size header; protocol corrupted");
            win32::throw_last_error(win32::error::invalid_state);
        }
        if (dw_size < min_payload)
        {
            LOG("console_control_thread: malformed payload size=%lu; protocol corrupted", dw_size);
            win32::throw_last_error(win32::error::invalid_state);
        }

        // ── 阶段 3: 精确读结构体剩余字段 ──
        const auto body_len = min_payload - sizeof(DWORD);
        std::array<std::byte, sizeof(CONSOLEENDTASKDATA) - sizeof(DWORD)> body{};
        status = reader.read_exact(std::span{body}.first(body_len), read);
        if (status == win32::cancellable_read::status::cancelled)
            return false;
        if (status != win32::cancellable_read::status::data)
        {
            LOG("console_control_thread: partial payload; protocol corrupted");
            win32::throw_last_error(win32::error::invalid_state);
        }

        // ── 阶段 4: 跳过 dwSize 大于结构体的扩展尾部（正常为 0）──
        auto extra = static_cast<size_t>(dw_size) - min_payload;
        std::array<std::byte, 256> sink{};
        while (extra != 0)
        {
            const auto want = std::min(extra, sink.size());
            status = reader.read_exact(std::span{sink}.first(want), read);
            if (status == win32::cancellable_read::status::cancelled)
                return false;
            if (status != win32::cancellable_read::status::data)
            {
                LOG("console_control_thread: partial payload tail; protocol corrupted");
                win32::throw_last_error(win32::error::invalid_state);
            }
            extra -= want;
        }

        forward_message(code, std::span{body}.first(body_len), body_len);
        return true;
    }

    // 把完整消息转发给 CSRSS。结构体 = [dwSize(4)][body]。
    void forward_message(CONSOLECONTROL code, std::span<const std::byte> body, size_t body_len)
    {
        switch (code)
        {
        case ConsoleNotifyConsoleApplication: {
            CONSOLENOTIFYAPPDATA d{};
            std::memcpy(reinterpret_cast<std::byte *>(&d) + sizeof(DWORD), body.data(), body_len);
            CONSOLE_PROCESS_INFO cpi{d.dwProcessID, CPI_NEWPROCESSWINDOW};
            LOG("console_control_thread: NotifyConsoleApplication pid=%lu", d.dwProcessID);
            _console_control(ConsoleNotifyConsoleApplication, &cpi, sizeof(cpi));
            break;
        }
        case ConsoleSetForeground: {
            // GH#13211: 新版 WT 不再发送此消息，改为本地处理；这里只
            // 消费消息保持协议同步（老版本 WT 可能仍发送）。
            CONSOLESETFOREGROUNDDATA d{};
            std::memcpy(reinterpret_cast<std::byte *>(&d) + sizeof(DWORD), body.data(), body_len);
            LOG("console_control_thread: ConsoleSetForeground pid=%lu foreground=%d", d.ProcessId, d.Foreground);
            break;
        }
        case ConsoleEndTask: {
            CONSOLEENDTASKDATA d{};
            std::memcpy(reinterpret_cast<std::byte *>(&d) + sizeof(DWORD), body.data(), body_len);
            CONSOLEENDTASK c{reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(d.ProcessId)), nullptr,
                             d.ConsoleEventCode, d.ConsoleFlags};
            LOG("console_control_thread: ConsoleEndTask pid=%lu event=%lu flags=0x%08lx", d.ProcessId,
                d.ConsoleEventCode, d.ConsoleFlags);
            _console_control(ConsoleEndTask, &c, sizeof(c));
            break;
        }
        default:
            break;
        }
    }

    PFN_ConsoleControl _console_control = nullptr;
    win32::cancellable_read _reader;
    win32::handle_view _closed_event;
    win32::basic_thread _thread;
};

} // namespace corehost::defterm

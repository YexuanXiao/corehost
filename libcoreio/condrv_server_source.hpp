#pragma once

#include "condrv_io.hpp"

#include "utility/log.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/wait.hpp"
#include "win32/thread.hpp"

#include <Windows.h>

#include <atomic>
#include <cassert>
#include <mutex>

namespace corehost::coreio
{

// Standalone ConDrv source. It owns one reader thread and hands each message
// straight to a handler supplied by the caller. The handler returns whether it
// completed the message or copied it into a pending request; the source never
// waits for pending work. The previous completion is submitted by the next
// READ_IO, matching the driver's piggyback model. It deliberately knows nothing
// about console state, ConPTY, or the old window_console_session; whatever the
// handler does with a message is the caller's business.
template <typename Transport, typename Handler>
class condrv_server_source
{
  public:
    // handler 必须在构造时给出：reader 线程一旦 start() 就会调用它，
    // 不存在"先构造、后 set_handler"的合法窗口。
    condrv_server_source(Transport &transport, Handler &handler)
        : transport_{transport}, handler_{handler}, stopped_event_{win32::create_tag, true, false}
    {
    }
    condrv_server_source(const condrv_server_source &) = delete;

    condrv_server_source &operator=(const condrv_server_source &) = delete;

    void start()
    {
        thread_ = win32::basic_thread{&condrv_server_source::thread_entry, this, {.name = u"corehost-condrv-source"}};
    }

    void request_stop() noexcept
    {
        stop_requested_.store(true, std::memory_order_relaxed);
        if constexpr (requires { transport_.request_stop(); })
        {
            transport_.request_stop();
        }
    }

    void stop_and_join()
    {
        request_stop();
        transport_.cancel();
        assert(thread_.valid());
        thread_.join();
    }

    [[nodiscard]] win32::event_view stopped_event() const noexcept
    {
        return stopped_event_.view();
    }

  private:
    static DWORD WINAPI thread_entry(LPVOID self)
    {
        static_cast<condrv_server_source *>(self)->run();
        return 0;
    }

    [[nodiscard]] bool stop_requested() const noexcept
    {
        return stop_requested_.load(std::memory_order_relaxed);
    }

    void run()
    {
        // run() 可能从多个分支提前返回：用 std::lock_guard 的 adopt_lock 语义保证
        // 退出时一定 unlock()（= set()），否则等待 stopped_event() 的调用方会永久挂起。
        // adopt_lock 不调用 lock()：stopped_event_ 初始就是"未置位/已锁定"状态；
        // 析构里 set() 失败会抛异常，而析构默认 noexcept，于是直接 terminate——
        // 事件句柄有效时 SetEvent 不应失败，失败就是内部 bug，不能静默吞掉。
        std::lock_guard<win32::event> guard{stopped_event_, std::adopt_lock};

        io_msg message{};
        CD_IO_COMPLETE *previous = nullptr;

        for (;;)
        {
            if (stop_requested())
            {
                return;
            }

            const auto result = transport_.read(previous, message);
            if (result == read_io_result::got_message)
            {
                const auto state = handler_.handle(message);
                if (state == request_state::pending)
                {
                    // The handler owns a copy of the message; the source can
                    // immediately read the next request without waiting.
                    previous = nullptr;
                }
                else
                {
                    previous = next_read_completion(message);
                }
                reset_request_payload(message);
                continue;
            }
            if (result == read_io_result::disconnected)
            {
                return;
            }

            if (stop_requested())
            {
                return;
            }

            transport_.wait();
        }
    }

    Transport &transport_;
    Handler &handler_;
    std::atomic_bool stop_requested_{};
    win32::event stopped_event_;
    win32::basic_thread thread_;
};

} // namespace corehost::coreio

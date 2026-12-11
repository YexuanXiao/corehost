#pragma once

#include "condrv_io.hpp"
#include "server_loop.hpp"

#include "utility/log.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/wait.hpp"
#include "win32/thread.hpp"

#include <Windows.h>

#include <cassert>
#include <mutex>

namespace corehost::coreio
{

// Standalone ConDrv source. It owns one reader thread and hands each message
// straight to a handler supplied by the caller, so no other thread sits between
// the read and the work. The previous completion is submitted by the next
// READ_IO, matching the driver's piggyback model. It deliberately knows nothing
// about console state, ConPTY, or the old window_console_session; whatever the
// handler does with a message is the caller's business.
//
// Handler must provide bool handle(io_msg &). Returning false asks the reader to
// stop. The handler runs on the reader thread and owns the decision of when the
// message completes.
template <typename Transport, typename Handler>
class condrv_server_source
{
  public:
    // handler 必须在构造时给出：reader 线程一旦 start() 就会调用它，
    // 不存在"先构造、后 set_handler"的合法窗口。
    condrv_server_source(Transport &transport, Handler &handler)
        : transport_{transport}, handler_{handler}, stop_event_{win32::create_tag, true, false},
          done_event_{win32::create_tag, false, false}, stopped_event_{win32::create_tag, true, false}
    {
    }
    condrv_server_source(const condrv_server_source &) = delete;

    // Called by the handler when the current frame is complete. The reader
    // keeps the frame and its io_msg alive until this event fires.
    void complete_current() noexcept
    {
        done_event_.set();
    }

    condrv_server_source &operator=(const condrv_server_source &) = delete;

    void start()
    {
        thread_ = win32::basic_thread{&condrv_server_source::thread_entry, this, {.name = u"corehost-condrv-source"}};
    }

    void stop_and_join()
    {
        stop_event_.set();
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
        return win32::wait_one(stop_event_, 0).signaled();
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

            previous = next_read_completion(message);

            const auto result = transport_.read(previous, message);
            if (result == read_io_result::got_message)
            {
                done_event_.reset();
                if (!handler_.handle(message, done_event_.view()))
                {
                    return;
                }

                const auto completed = win32::wait_any(done_event_, stop_event_, INFINITE);
                if (!completed.signaled() || completed.index != 0)
                {
                    return;
                }
                previous = &message.complete;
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
    win32::event stop_event_;
    win32::event done_event_;
    win32::event stopped_event_;
    win32::basic_thread thread_;
};

} // namespace corehost::coreio

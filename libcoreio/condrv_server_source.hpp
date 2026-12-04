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
#include <utility>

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
    explicit condrv_server_source(Transport &transport)
        : transport_{transport}, stop_{win32::create_tag, true, false}, done_{win32::create_tag, false, false},
          stopped_{win32::create_tag, true, false}
    {
    }
    condrv_server_source(const condrv_server_source &) = delete;

    // 由调用方在自身构造完成后设置：handler_ 往往就是调用方自己。
    void set_handler(Handler &handler) noexcept
    {
        handler_ = &handler;
    }

    // Called by the handler when the current frame is complete. The reader
    // keeps the frame and its io_msg alive until this event fires.
    void complete_current() noexcept
    {
        done_.set();
    }

    condrv_server_source &operator=(const condrv_server_source &) = delete;

    void start()
    {
        thread_ = win32::basic_thread{&condrv_server_source::thread_entry, this, {.name = u"corehost-condrv-source"}};
    }

    void stop_and_join()
    {
        stop_.set();
        transport_.cancel();
        assert(thread_.valid());
        thread_.join();
    }

    [[nodiscard]] win32::handle_view stopped_event() const noexcept
    {
        return stopped_.view();
    }

  private:
    static DWORD WINAPI thread_entry(LPVOID self)
    {
        static_cast<condrv_server_source *>(self)->run();
        return 0;
    }

    [[nodiscard]] bool stop_requested() const noexcept
    {
        return win32::wait_one(stop_, 0).signaled();
    }

    void run()
    {
        struct stop_guard
        {
            win32::event &event;
            ~stop_guard()
            {
                (void)::SetEvent(event.get());
            }
        } guard{stopped_};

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
                done_.reset();
                if (!handler_->handle(message, done_.view()))
                {
                    return;
                }

                const auto completed = win32::wait_any(done_, stop_, INFINITE);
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
    Handler *handler_{};
    win32::event stop_;
    win32::event done_;
    win32::event stopped_;
    win32::basic_thread thread_;
};

} // namespace corehost::coreio
